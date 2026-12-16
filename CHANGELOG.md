# Storage Wiper changelog

## Unreleased

- Random Fill and DoD verification now compares the SHA-256 digest of the
  intended final pass with a full readback before TRIM.
- The helper limits progress updates to the initiating connection and clients
  authorized to observe that job. Only the initiating connection can cancel it.
- D-Bus, the CLI and certificates now report explicit wipe outcomes. The CLI
  distinguishes cancelled verification from a failed check. An `UNKNOWN`
  result exits with status 1 and means the job may still be running.
- Certificate exports preserve existing files and fail on name collisions.
  Use a fresh basename for each export.
- **Stop and Close** prevents queued starts and unmounts. Separate workers
  handle cancellation while other requests wait for authorization. Reconnecting
  no longer repeats known completion events.
- Split helper planning, execution and job management into separate components.
  Meson now generates D-Bus bindings from the interface XML.
- Added ThreadSanitizer testing with instrumented GLib libraries and updated
  the Arch Linux package to 1.6.0.

## 1.6.0 — 2026-11-12

- Added single-use wipe plans tied to the caller. The helper rechecks device
  identity, size, partition offset and erase scope before writing.
- Clients can reconnect to running jobs and retrieve job history. Closing the
  GUI now offers the option to leave jobs running or stop them and wait.
- Certificates include the confirmed device identity, affected devices,
  firmware method, plan ID and peak throughput.
- **Wipes with unwritable sectors now fail** and produce no success certificate.
- Added LVM signature and device-mapper checks. The helper withholds targets
  when it cannot establish their status.
- Moved polkit authorization off the main loop, added request limits and
  enabled sandboxed helper activation through systemd.
- Fixed ATA erase command delivery and timeouts. NVMe Sanitize now checks
  that the final status belongs to the submitted command.

## 1.5.4 — 2026-10-10

- Corrected the statistical threshold that caused false Random Fill verification failures.
- Opening the application again now brings the existing window forward and
  keeps active wipes running.

## 1.5.3 — 2026-10-10

- Raised NVMe temperature warning and critical thresholds to 70 °C and 80 °C.
  Disk tooltips now show the vendor’s spare capacity threshold.

## 1.5.2 — 2026-10-10

- Clients now identify incompatible older helpers when loading the disk list.
- Arch Linux upgrades stop idle helpers so the next request loads the new
  version. Active operations continue uninterrupted.
- Reorganized documentation into tutorials, guides, reference and explanation.

## 1.5.1 — 2026-10-06

- Added specific rejection messages for overlapping wipes, unsupported
  algorithms and worker startup failures. Duplicate confirmations are ignored.
- Fixed retries after bad sectors. Writes now stop if the correct device
  offset cannot be restored.
- Validated SMART target paths and rejected malformed D-Bus progress signals.
- Fixed log rotation failures, dependency resolution deadlocks and helper
  restarts during package upgrades.
- Unknown CLI arguments now print usage and exit with status 2.

## 1.5.0 — 2026-09-09

- Added NVMe Sanitize with live progress and a Format NVM fallback.
- Added individual partition wipes and parallel wipes on separate devices,
  each with independent progress and cancellation.
- Added JSON and text certificates, NIST SP 800-88 categories and saved
  algorithm and verification preferences.
- Added skipped-sector reporting and TRIM after successful SSD wipes and
  any requested verification.

## 1.4.3 — 2026-09-04

- Fixed ATA SMART reads, checksum validation and temperature parsing. Added
  support for drives behind compatible USB bridges and SAS controllers.
- Added SSD and eMMC wear indicators and NVMe spare capacity. Full SMART
  details now reach disk tooltips and CLI JSON output.
- Retained slow SMART results for the next refresh.

## 1.4.2 — 2026-08-14

- Added statistical verification for Random Fill and DoD and switched random
  passes in Schneier, VSITR and GOST to the kernel random generator.
- Fixed sibling partition matching during unmount, resolved symlinks before
  device validation and required authorization for algorithm queries.
- Added disk serial numbers and ATA health verdicts. Fixed a D-Bus reconnect deadlock.

## 1.4.1 — 2026-05-21

- Restored missing warning and error icons in disk rows.
- Updated wipe and verification buffers to use `std::span` and simplified log timestamps.

## 1.4.0 — 2026-05-21

- Enabled ATA Secure Erase in the privileged helper. Added a verification
  status panel, algorithm warnings and SSD compatibility hints.
- Added exclusive device opens, authorization for path validation and
  kernel-generated random buffers. Wipes now fail on synchronization errors.
- Fixed unmount target matching and cache invalidation before verification.
- Limited waits for slow SMART queries and fixed CLI cancellation handling,
  JSON escaping and D-Bus proxy lifetime issues.

## 1.3.3 — 2026-02-20

- Made disk operations asynchronous and added structured error handling.
- Fixed CLI version reporting to use the build version.
- Introduced a shared random buffer generator and consolidated lint commands.

## 1.3.2 — 2026-01-27

- Standardized timestamped logging and simplified wipe algorithm lookup.
- Added Clang Static Analyzer, Valgrind and sanitizer builds.

## 1.3.1 — 2026-01-27

- Accelerated disk discovery with parallel SMART queries, a single pass
  through the mount table and a 500 ms result cache.

## 1.3.0 — 2026-01-22

- Introduced `storage-wiper-cli` for scripted wipes and JSON disk listings.
- Added SMART health indicators, post-wipe verification options and Arch
  Linux installation hooks.

## 1.2.0 — 2026-01-22

- Added AppStream metadata and a hardened systemd service.
- Added wipe speed and time estimates to the progress view and desktop notifications on completion.
- Centralized wipe eligibility and algorithm validation and added shared
  handling for partial writes and retries.

## 1.1.0 — 2025-12-31

- Improved D-Bus handling for privileged disk operations and added reconnection support.
- Added partition-aware unmounting, algorithm tests and C++23 support.

## 1.0.0 — 2025-12-08

- Initial GTK4 and libadwaita release with eight wipe algorithms and support
  for HDDs, SSDs, NVMe drives and USB storage.
