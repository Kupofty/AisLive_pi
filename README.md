# AisLive_pi

AisLive_pi is an OpenCPN plugin that connects to the [OpenWaters.io](https://openwaters.io/) AIS stream to retrieve and display live vessel traffic over the internet.


### Features

- **Live AIS data:** Receives vessel information from OpenWaters.io.
- **Geographical monitoring:** Tracks vessels within a selected area.
- **Follow Boat:** Automatically updates the monitoring area based on vessel position.
- **MMSI tracking:** Monitors specific vessels using their MMSI.
- **Background operation:** Receives AIS data without keeping the plugin window open.


### Limitations

- Requires internet connectivity.
- Depends on online AIS coverage and data availability.
- Does not replace a physical AIS receiver.
- Internet-based AIS data may be delayed or incomplete.


## Documentation

Full documentation is available in the [User Manual](https://kupofty.github.io/AisLive_pi/aislive_plugin/index.html).


## Installation

- **From the plugin catalogue (recommended)**  
Open OpenCPN and go to **Options → Plugins**, then install *AisLive* from the list.

- **From packages**  
Download prebuilt packages from [Cloudsmith](https://cloudsmith.io/~kupoftyopencpn/repos/).

- **From source**  
See [INSTALL.md](INSTALL.md) or the [User Manual](https://kupofty.github.io/AisLive_pi/aislive_plugin/index.html) for build instructions.