#ifndef DIALOG_MAIN_GUI
#define DIALOG_MAIN_GUI

#include "main_ui_base.h"

#include "ais-stream/ais_stream_client.h"

class Plugin;

// Main class
class DialogMainGui : public DialogMainGuiBase
{
    public:
        DialogMainGui(wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title = _("AisLive Plugin GUI"),
                      const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxDefaultSize, long style = wxDEFAULT_DIALOG_STYLE);
        ~DialogMainGui();
        Plugin* plugin = nullptr;

        void activateFollowBoatMode();
        void updateSearchZoneOnCoord(double lat, double lon);
        void updateBoatPosition(double lat, double lon);
        void updateSearchBoxSize(double degrees);
        double getSearchBoxSize();
        void StopAisStream();
        bool isStreamingData();
        void refreshTokenState();

        // Publishes own-vessel (!AIVDO) sentences while the checkbox is ticked.
        void publishOwnData(const wxString& sentence);

    protected:
        void OnClose(wxCloseEvent& event) override;
        void OnButtonClick_startStream(wxCommandEvent& event) override;
        void OnButtonClick_stopStream(wxCommandEvent& event) override;
        void OnScroll_UpdateSearchBoxSize(wxScrollEvent& event) override;
        void OnScrollThumbRelease_UpdateSearchBoxSize(wxScrollEvent& event) override;
        void OnCheckBox_FollowBoatMode(wxCommandEvent& event) override;
        void OnButtonClick_AddMmsiToList(wxCommandEvent& event) override;
        void OnButtonClick_ClearMmsiList(wxCommandEvent& event) override;
        void OnButtonClick_DeleteMmsiFromList(wxCommandEvent& event) override;
        void OnDataViewListCtrlItemValueChanged_updateMmsiList(wxDataViewEvent& event) override;
        void m_checkBox_activateVesselFollowingOnCheckBox(wxCommandEvent& event) override;

    private:
        AisStreamClient m_aisStream;

        void StartAisStream();
        void RestartAisStream();
        void OnAisStreamStateChanged(AisStreamClient::State state, const wxString& detail);
        void OnAisRoleReceived(AisStreamClient::Role role, const wxString& name);
        void updateSearchPosition(double lat, double lon);

        // Publishing needs a token: without one, untick and gray out the box.
        void updatePublishCheckbox();

        // Debug tab: hidden by default, toggled with Ctrl+Shift+D.
        void ShowDebugTab(bool show);

        int m_debugTabIndex = wxNOT_FOUND; // position to restore the tab to
        wxString m_debugTabTitle;

        bool m_initialBoatPositionSet = false;
        bool m_followBoatMode = true;

        double m_boatLatitude = 0;
        double m_boatLongitude = 0;
        double m_searchLatitude = 0;
        double m_searchLongitude = 0;
        double m_searchBoxSize = 1.0;
        bool m_getSnapshot = false;
        bool m_getOwnData = false;
};

#endif //DIALOG_MAIN_GUI