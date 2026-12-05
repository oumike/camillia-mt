### Fixed
- CardputerZero: when another application holds the LoRa radio GPIOs, Camillia reports a radio initialization failure instead of repeatedly freezing during transmissions. The radio remains unavailable until the conflict is cleared.

### Changed
- The CardputerZero build wrapper closes Docker Desktop after building if it started Docker and no other containers are running.
