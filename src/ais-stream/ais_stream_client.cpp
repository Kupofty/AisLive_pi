#include "ais_stream_client.h"
#include "settings/global_settings.h"

#include <algorithm>
#include <chrono>
#include <json/json.h>

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketHttpHeaders.h>
#include <ixwebsocket/IXWebSocketMessageType.h>



namespace {

constexpr char kAisUrl[] = "wss://ais.openwaters.io/v1/stream";

// Reconnect backoff: wait kInitialBackoffSeconds after the first failure,
// double on each consecutive failure up to the cap, reset once a session
// reaches Running. A server rejection (type:"error" frame) jumps straight
// to the cap so a locked-out client doesn't hammer the server.
constexpr int kInitialBackoffSeconds = 2;
constexpr int kMaxBackoffSeconds     = 30;

// Subscription area size ceiling: the GUI slider picks the box size, but it
// is capped by auth mode — 10x10 degrees standard, 20x20 once token auth
// unlocks the larger area.
constexpr double kStandardMaxBoxSizeDegrees = 10.0;
constexpr double kTokenMaxBoxSizeDegrees    = 20.0;


void ProcessAisEvent(const Json::Value& ev, const std::function<void(const wxString&)>& sendSentence)
{
    // Welcome message
    if (!ev.isMember("type") || ev["type"].asString() != "event")
      return;

    // Skip filtered MMSI if enabled
    if(g_filterMMSI)
    {
      if (!ev.isMember("mmsi") || !ev["mmsi"].isNumeric())
        return;

      const int mmsi = ev["mmsi"].asUInt();
      if (mmsi == g_myMMSI)
        return;
    }

    // Skip synthesized reports if disabled
    if (!g_acceptSynthesizedReports)
    {
      if (ev.isMember("synthesized") &&
          ev["synthesized"].isBool() &&
          ev["synthesized"].asBool())
      {
        return;
      }
    }

    // Parse NMEA field & Send to OCPN
    if (!ev.isMember("nmea") || !ev["nmea"].isArray())
      return;

    for (const auto& sentence : ev["nmea"])
    {
      if (!sentence.isString())
        continue;

      std::string raw = sentence.asString();

      // Remove optional NMEA tag block / receiver metadata (Example: \s:2573010,c:1787234980*03\!BSVDM...)
      size_t pos = raw.find('!');

      if (pos == std::string::npos)
        continue;

      raw = raw.substr(pos);

      // Accept both standard AIS VDM formatters.
      if (raw.rfind("!AIVDM,", 0) != 0 &&
          raw.rfind("!BSVDM,", 0) != 0)
      {
        continue;
      }

      // Convert to wxString.
      wxString nmea = wxString::FromUTF8(raw.c_str());

      // Ensure NMEA line termination.
      if (!nmea.EndsWith("\r\n"))
        nmea += "\r\n";

      // Publish sentence to OpenCPN.
      sendSentence(nmea);
    }
}

} // end of namespace



/////////////
/// Class ///
/////////////
AisStreamClient::AisStreamClient()
{
    // Required once per process before any ix::WebSocket is used; safe to
    // call more than once across multiple client instances. On Windows this
    // does WSAStartup().
    ix::initNetSystem();
}

AisStreamClient::~AisStreamClient()
{
    Stop();
    ix::uninitNetSystem();
}



////////////////
/// Messages ///
////////////////
std::string AisStreamClient::BuildSubscribeMessage(double latitude, double longitude, double boxSizeDegrees,
                                                   bool activateVesselsFollowing, std::vector<uint32_t> mmsiList = {},
                                                   bool snapshot = false,
                                                   bool getOwnData = false) const
{
    // Clamp the GUI-selected box size to what the current auth mode allows.
    const double maxBoxSizeDegrees = m_useToken ? kTokenMaxBoxSizeDegrees : kStandardMaxBoxSizeDegrees;
    boxSizeDegrees = std::min(boxSizeDegrees, maxBoxSizeDegrees);

    // Search area centered on search position
    Json::Value box(Json::arrayValue);
    box.append(latitude  - boxSizeDegrees / 2.0);
    box.append(longitude - boxSizeDegrees / 2.0);
    box.append(latitude  + boxSizeDegrees / 2.0);
    box.append(longitude + boxSizeDegrees / 2.0);

    Json::Value bbox(Json::arrayValue);
    bbox.append(box);

    // Build MMSI array.
    Json::Value mmsiArray(Json::arrayValue);
    for (const uint32_t mmsi : mmsiList)
    {
        mmsiArray.append(Json::UInt(mmsi));
    }

    //Fill request message
    Json::Value sub_msg;
    sub_msg["type"] = "subscribe";

    //if(boxSizeDegrees != 0) //if not bbox & no mmsi = subscribe to everything, need better tier
    sub_msg["bbox"] = bbox;

    if (!mmsiList.empty() && activateVesselsFollowing)
        sub_msg["mmsi"] = mmsiArray;

    sub_msg["snapshot"] = snapshot;

    sub_msg["own"] = getOwnData;

    Json::FastWriter writer;
    std::string sub_str = writer.write(sub_msg);

    // Remove trailing newline.
    if (!sub_str.empty() && sub_str.back() == '\n')
    {
        sub_str.pop_back();
    }

    return sub_str;
}

bool AisStreamClient::HandleMessage(const std::string& payload)
{
    Json::Value ev;
    Json::Reader reader;

    if (reader.parse(payload, ev))
    {
        // Report every frame as received, before any filtering.
        ReportCallback reportCb;
        {
            std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
            reportCb = m_onReport;
        }
        if (reportCb)
        {
            Json::StyledWriter writer;
            reportCb(writer.write(ev));
        }

        // e.g. {"type":"error","error":"concurrent streams per address
        // exceeded"}; the server closes the connection after sending it, so
        // surface the reason and let the caller pace the retry.
        if (ev.isMember("type") && ev["type"].asString() == "error")
        {
            const wxString reason = ev["error"].isString()
                                        ? wxString::FromUTF8(ev["error"].asString().c_str())
                                        : wxString("server error");
            SetState(State::Error, reason);
            return true;
        }

        if (ev.isMember("type") && ev["type"].asString() == "welcome")
        {
            HandleWelcome(ev);
            return false;
        }

        if (m_onSentence)
        {
            ProcessAisEvent(ev, m_onSentence);
        }
    }

    return false;
}

void AisStreamClient::HandleWelcome(const Json::Value& ev)
{
    const std::string role = ev["role"].isString() ? ev["role"].asString() : std::string();
    const bool feeder = ev["feeder"].isBool() && ev["feeder"].asBool();

    // A feeder normally keeps role "personal" and sets the feeder flag, so check the flag first.
    Role result = Role::Other;
    if (feeder || role == "feeder")
        result = Role::Feeder;
    else if (role == "personal")
        result = Role::Personal;
    else if (role == "anonymous")
        result = Role::Anonymous;

    RoleCallback cb;
    {
        std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
        cb = m_onRoleReceived;
    }

    if (cb)
    {
        cb(result, wxString::FromUTF8(role.c_str()));
    }
}



///////////////
/// State   ///
///////////////
void AisStreamClient::SetStateCallback(StateCallback onStateChanged)
{
    std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
    m_onStateChanged = std::move(onStateChanged);
}

void AisStreamClient::SetReportCallback(ReportCallback onReport)
{
    std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
    m_onReport = std::move(onReport);
}

void AisStreamClient::SetRoleCallback(RoleCallback onRoleReceived)
{
    std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
    m_onRoleReceived = std::move(onRoleReceived);
}

void AisStreamClient::SetState(State state, const wxString& detail)
{
    // Copy the callback out under the lock rather than holding the lock
    // while invoking it, so a SetStateCallback() call from another thread
    // can't block on (or deadlock with) whatever the callback itself does.
    StateCallback cb;
    {
        std::lock_guard<std::mutex> lock(m_stateCallbackMutex);
        cb = m_onStateChanged;
    }

    if (cb)
    {
        cb(state, detail);
    }
}



/////////////////////////
/// Public interface  ///
/////////////////////////
void AisStreamClient::SetTokenEnabled(bool enabled)
{
    m_useToken = enabled;
}

void AisStreamClient::SetToken(const wxString& token)
{
    m_token = token;
}

bool AisStreamClient::IsStreaming() const
{
    return m_streaming.load();
}

bool AisStreamClient::Publish(const std::string& sentence)
{
    // The server only accepts publish frames from a token holder.
    if (!m_streaming.load() || !m_useToken)
        return false;

    Json::Value nmea(Json::arrayValue);
    nmea.append(sentence);

    Json::Value msg;
    msg["type"] = "publish";
    msg["nmea"] = nmea;

    Json::FastWriter writer;

    std::lock_guard<std::mutex> lock(m_socketMutex);
    if (!m_socket || m_socket->getReadyState() != ix::ReadyState::Open)
        return false;

    return m_socket->send(writer.write(msg)).success;
}

void AisStreamClient::Start(double latitude, double longitude, double boxSizeDegrees, bool activateVesselsFollowing, std::vector<uint32_t> mmsiList, bool snapshot, bool getOwnData, SentenceCallback onSentence)
{
    if (m_streaming.load())
    {
        return; // already running
    }

    // Token mode: authenticate and use the 20 x 20 degree zone. Refuse to
    // connect without a token rather than silently falling back to
    // anonymous access (the server would reject the oversized box anyway).
    std::string authToken;
    if (m_useToken)
    {
        if (m_token.empty())
        {
            SetState(State::Error, wxString("Token is missing"));
            return;
        }
        authToken = m_token;
    }

    // Stop() always joins, but assigning to a still-joinable std::thread
    // calls std::terminate; make sure any previous supervisor is reaped.
    if (m_thread.joinable())
    {
        m_thread.join();
    }

    m_onSentence = std::move(onSentence);
    m_streaming = true;
    m_thread = std::thread(&AisStreamClient::SupervisorFunc, this,
                           BuildSubscribeMessage(latitude, longitude, boxSizeDegrees, activateVesselsFollowing, mmsiList, snapshot, getOwnData),
                           std::move(authToken));
}

void AisStreamClient::SupervisorFunc(std::string subscribeMsg, std::string authToken)
{
    int backoffSeconds = kInitialBackoffSeconds;

    while (m_streaming.load())
    {
        SetState(State::Connecting);

        // Per-session flags. Only this thread touches them: the socket's
        // read loop runs on it (run() below), so the message callback does
        // too.
        bool reachedRunning = false;
        bool serverRejected = false;
        bool errorReported  = false;

        auto socket = std::make_unique<ix::WebSocket>();
        socket->setUrl(kAisUrl);

        if (!authToken.empty())
        {
            // Sent with the WebSocket handshake; the token is never put in
            // the URL (it would end up in logs).
            ix::WebSocketHttpHeaders headers;
            headers["Authorization"] = "Bearer " + authToken;
            socket->setExtraHeaders(headers);
        }

        // This loop owns retry pacing. The library's automatic reconnection
        // is no help here: it only backs off between consecutive failed
        // handshakes and reconnects instantly after a session that connected
        // and then dropped - which is exactly what a rejected subscribe
        // looks like (the server completes the handshake, sends a
        // type:"error" frame, and closes).
        socket->disableAutomaticReconnection();

        socket->setOnMessageCallback(
            [this, &subscribeMsg, &reachedRunning, &serverRejected, &errorReported](const ix::WebSocketMessagePtr& msg)
            {
                switch (msg->type)
                {
                case ix::WebSocketMessageType::Open:
                {
                    // Send the subscribe request once the connection is up.
                    // Scoped so the lock is released before SetState() below
                    // invokes the (user-supplied) state callback.
                    {
                        std::lock_guard<std::mutex> lk(m_socketMutex);
                        if (m_socket)
                        {
                            m_socket->send(subscribeMsg);
                        }
                    }
                    reachedRunning = true;
                    SetState(State::Running);
                    break;
                }

                case ix::WebSocketMessageType::Message:
                    if (HandleMessage(msg->str))
                    {
                        // Server rejected the subscribe (type:"error" frame,
                        // already surfaced by HandleMessage); it closes the
                        // connection right after.
                        serverRejected = true;
                        errorReported = true;
                    }
                    break;

                case ix::WebSocketMessageType::Error:
                    errorReported = true;
                    SetState(State::Error, wxString::FromUTF8(msg->errorInfo.reason.c_str()));
                    break;

                case ix::WebSocketMessageType::Close:
                    // A close from our own Stop()/Restart() arrives with
                    // m_streaming already false; the supervisor reports
                    // Stopped when it exits. Don't overwrite a more specific
                    // reason already shown for this session.
                    if (m_streaming.load() && !errorReported)
                    {
                        SetState(State::Error, wxString("connection lost"));
                    }
                    break;

                default:
                    break; // Ping/Pong/Fragment are handled internally by the library.
                }
            });

        ix::WebSocket* raw = nullptr;
        {
            // Publish the socket so Stop() can close() it from another
            // thread. Recheck the flag under the same lock so the socket can
            // never appear after Stop() has already looked for one to close.
            std::lock_guard<std::mutex> lock(m_socketMutex);
            if (!m_streaming.load())
            {
                break;
            }
            m_socket = std::move(socket);
            raw = m_socket.get();
        }

        // Blocks on this thread until the session ends: connect failure,
        // drop, server close, or Stop() closing the socket (close() also
        // cancels an in-flight handshake).
        raw->run();

        // Tear down unlocked so Stop() never waits on the destructor.
        std::unique_ptr<ix::WebSocket> finished;
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            finished = std::move(m_socket);
        }
        finished.reset();

        if (!m_streaming.load())
        {
            break;
        }

        if (serverRejected)
        {
            backoffSeconds = kMaxBackoffSeconds; // explicit rejection; don't hammer the server
        }
        else if (reachedRunning)
        {
            backoffSeconds = kInitialBackoffSeconds; // had a good session; retry soon
        }
        SleepWhileStreaming(backoffSeconds);
        backoffSeconds = std::min(backoffSeconds * 2, kMaxBackoffSeconds);
    }

    SetState(State::Stopped);
}

void AisStreamClient::SleepWhileStreaming(int seconds)
{
    // Chunked so Stop() never waits out a full backoff interval.
    for (int i = 0; i < seconds * 10 && m_streaming.load(); ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void AisStreamClient::Stop()
{
    // m_streaming means "streaming wanted": clearing it ends the supervisor
    // loop, cuts any backoff sleep short, and tells the Close handler this
    // teardown is deliberate, not a drop.
    m_streaming = false;

    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        if (m_socket)
        {
            // Unblocks the supervisor's run(); the supervisor owns teardown.
            m_socket->close();
        }
    }

    if (m_thread.joinable())
    {
        m_thread.join();
    }
}

void AisStreamClient::Restart(double latitude, double longitude, double boxSizeDegrees, bool activateVesselsFollowing, std::vector<uint32_t> mmsiList, bool snapshot, bool getOwnData, SentenceCallback onSentence)
{
    if (!m_streaming.load())
    {
        return;
    }

    Stop();
    Start(latitude, longitude, boxSizeDegrees, activateVesselsFollowing, mmsiList, snapshot, getOwnData, std::move(onSentence));
}