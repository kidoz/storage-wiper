# Changelog

All notable changes to Storage Wiper are documented here.

## [Unreleased]

## [1.7.1] - 2026-12-16

### Changed

- Updated the Arch Linux package to 1.7.0.
- Redesigned the full-color and symbolic application icons around a drive
  platter and eraser design, with an accessible title.
- Organized the changelog by change type under versioned releases.

## [1.7.0] - 2026-12-16

### Added

- D-Bus, the CLI and certificates now report explicit wipe outcomes. The CLI
  distinguishes cancelled verification from a failed check. An `UNKNOWN`
  result exits with status 1 and means the job may still be running.
- Added ThreadSanitizer testing with instrumented GLib libraries and updated
  the Arch Linux package to 1.6.0.

### Changed

- Random Fill and DoD verification now compares the SHA-256 digest of the
  intended final pass with a full readback before TRIM.
- Certificate exports preserve existing files and fail on name collisions.
  Use a fresh basename for each export.
- Split helper planning, execution and job management into separate components.
  Meson now generates D-Bus bindings from the interface XML.

### Fixed

- **Stop and Close** prevents queued starts and unmounts. Separate workers
  handle cancellation while other requests wait for authorization. Reconnecting
  no longer repeats known completion events.

### Security

- The helper limits progress updates to the initiating connection and clients
  authorized to observe that job. Only the initiating connection can cancel it.

## [1.6.0] - 2026-11-12

### Added

- Clients can reconnect to running jobs and retrieve job history. Closing the
  GUI now offers the option to leave jobs running or stop them and wait.
- Certificates include the confirmed device identity, affected devices,
  firmware method, plan ID and peak throughput.

### Changed

- **Wipes with unwritable sectors now fail** and produce no success certificate.

### Fixed

- Fixed ATA erase command delivery and timeouts. NVMe Sanitize now checks
  that the final status belongs to the submitted command.

### Security

- Added single-use wipe plans tied to the caller. The helper rechecks device
  identity, size, partition offset and erase scope before writing.
- Added LVM signature and device-mapper checks. The helper withholds targets
  when it cannot establish their status.
- Moved polkit authorization off the main loop, added request limits and
  enabled sandboxed helper activation through systemd.

## [1.5.4] - 2026-10-10

### Fixed

- Corrected the statistical threshold that caused false Random Fill verification failures.
- Opening the application again now brings the existing window forward and
  keeps active wipes running.

## [1.5.3] - 2026-10-10

### Fixed

- Raised NVMe temperature warning and critical thresholds to 70 °C and 80 °C.
  Disk tooltips now show the vendor’s spare capacity threshold.

## [1.5.2] - 2026-10-10

### Changed

- Arch Linux upgrades stop idle helpers so the next request loads the new
  version. Active operations continue uninterrupted.
- Reorganized documentation into tutorials, guides, reference and explanation.

### Fixed

- Clients now identify incompatible older helpers when loading the disk list.

## [1.5.1] - 2026-10-06

### Added

- Added specific rejection messages for overlapping wipes, unsupported
  algorithms and worker startup failures. Duplicate confirmations are ignored.

### Fixed

- Fixed retries after bad sectors. Writes now stop if the correct device
  offset cannot be restored.
- Fixed log rotation failures, dependency resolution deadlocks and helper
  restarts during package upgrades.
- Unknown CLI arguments now print usage and exit with status 2.

### Security

- Validated SMART target paths and rejected malformed D-Bus progress signals.

## [1.5.0] - 2026-09-09

### Added

- Added NVMe Sanitize with live progress and a Format NVM fallback.
- Added individual partition wipes and parallel wipes on separate devices,
  each with independent progress and cancellation.
- Added JSON and text certificates, NIST SP 800-88 categories and saved
  algorithm and verification preferences.
- Added skipped-sector reporting and TRIM after successful SSD wipes and
  any requested verification.

## [1.4.3] - 2026-09-04

### Added

- Added SSD and eMMC wear indicators and NVMe spare capacity. Full SMART
  details now reach disk tooltips and CLI JSON output.

### Fixed

- Fixed ATA SMART reads, checksum validation and temperature parsing. Added
  support for drives behind compatible USB bridges and SAS controllers.
- Retained slow SMART results for the next refresh.

## [1.4.2] - 2026-08-14

### Added

- Added statistical verification for Random Fill and DoD and switched random
  passes in Schneier, VSITR and GOST to the kernel random generator.
- Added disk serial numbers and ATA health verdicts. Fixed a D-Bus reconnect deadlock.

### Security

- Fixed sibling partition matching during unmount, resolved symlinks before
  device validation and required authorization for algorithm queries.

## [1.4.1] - 2026-05-21

### Changed

- Updated wipe and verification buffers to use `std::span` and simplified log timestamps.

### Fixed

- Restored missing warning and error icons in disk rows.

## [1.4.0] - 2026-05-21

### Added

- Enabled ATA Secure Erase in the privileged helper. Added a verification
  status panel, algorithm warnings and SSD compatibility hints.

### Fixed

- Fixed unmount target matching and cache invalidation before verification.
- Limited waits for slow SMART queries and fixed CLI cancellation handling,
  JSON escaping and D-Bus proxy lifetime issues.

### Security

- Added exclusive device opens, authorization for path validation and
  kernel-generated random buffers. Wipes now fail on synchronization errors.

## [1.3.3] - 2026-02-20

### Changed

- Made disk operations asynchronous and added structured error handling.
- Introduced a shared random buffer generator and consolidated lint commands.

### Fixed

- Fixed CLI version reporting to use the build version.

## [1.3.2] - 2026-01-27

### Added

- Added Clang Static Analyzer, Valgrind and sanitizer builds.

### Changed

- Standardized timestamped logging and simplified wipe algorithm lookup.

## [1.3.1] - 2026-01-27

### Changed

- Accelerated disk discovery with parallel SMART queries, a single pass
  through the mount table and a 500 ms result cache.

## [1.3.0] - 2026-01-22

### Added

- Introduced `storage-wiper-cli` for scripted wipes and JSON disk listings.
- Added SMART health indicators, post-wipe verification options and Arch
  Linux installation hooks.

## [1.2.0] - 2026-01-22

### Added

- Added AppStream metadata and a hardened systemd service.
- Added wipe speed and time estimates to the progress view and desktop notifications on completion.

### Changed

- Centralized wipe eligibility and algorithm validation and added shared
  handling for partial writes and retries.

## [1.1.0] - 2025-12-31

### Added

- Added partition-aware unmounting, algorithm tests and C++23 support.

### Changed

- Improved D-Bus handling for privileged disk operations and added reconnection support.

## [1.0.0] - 2025-12-08

### Added

- Initial GTK4 and libadwaita release with eight wipe algorithms and support
  for HDDs, SSDs, NVMe drives and USB storage.
