# AisLive_pi Changelog


--------------------------------------------------------------------------------------------
## [v1.2.0] / yyyy-mm-dd

### Added
- Accept !BSVDM inputs
- Option to filter out your own MMSI to prevent your boat from being displayed as an AIS target
- Option to reject synthesized reports
- Display user role on connection
- Add reports logs (debug mode)
- Publish own ship position (AIVDO)

--------------------------------------------------------------------------------------------
## [v1.1.0] / 2026-11-20

### Added
- Use token to unlock 20°x20° search zone
- Follow vessels by MMSI 

### Fixed
- Update search box size request when slider is released


--------------------------------------------------------------------------------------------
## [v1.0.0] / 2026-10-04
### Initial release
- Add basic AIS stream subscription to OpenWaters.io
- Auto-reconnect
- Connection status
- Search position on boat (follow mode) or on cursor (manual selection)
- Select search box size up to 10°x10° (centered on selected search position)
