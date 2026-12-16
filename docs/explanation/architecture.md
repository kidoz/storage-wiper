# Architecture

Storage Wiper separates user interaction from root device access. The GUI uses
Model-View-ViewModel (MVVM) to keep GTK widgets separate from operation state;
the CLI shares the same D-Bus client and helper contracts.

## The privilege boundary

```mermaid
flowchart LR
    subgraph user[Normal user]
        View[GTK views] --> VM[MainViewModel]
        VM --> Client[DBusClient]
        CLI[CLI application] --> Client
    end
    Client <-->|System D-Bus| Helper
    subgraph root[Privileged helper]
        Helper[D-Bus handlers] --> Auth[Polkit authorization]
        Helper --> Disk[DiskService and SmartService]
        Helper --> Wipe[WipeService]
        Wipe --> Algorithm[Wipe algorithms]
        Algorithm --> Device[Block devices and firmware]
    end
```

Clients request operations through service interfaces. They do not gain root
privileges themselves. The helper checks the caller's polkit authorization,
validates canonical device paths, checks current eligibility, and performs the
device operation.

This boundary keeps authorization and device enforcement in the process that
actually opens disks. GUI confirmation helps the user choose deliberately;
it does not replace helper-side checks for a client that calls D-Bus directly.
The [D-Bus reference](../reference/dbus.md) describes each method and its
authorization action.

## MVVM and composition

[Application](../../src/Application.cpp) is the GUI composition root. It wires
the dependency-injection container, ViewModel, views, settings, and certificate
directory. [DBusClient](../../src/services/DBusClient.hpp) implements both
`IDiskService` and `IWipeService` for the unprivileged clients.

| Layer | Responsibility | Main code |
| --- | --- | --- |
| Views | Widgets, presentation, bindings, and user actions | [views](../../src/views/) |
| ViewModel | Selection, commands, confirmation flow, and per-device operation state | [MainViewModel](../../src/viewmodels/MainViewModel.cpp) |
| Models | Disk, health, algorithm, and progress data | [models](../../src/models/) |
| Service interfaces/client | Device-operation contracts and IPC | [services](../../src/services/) |
| Helper services | Enumeration, SMART, device claims, worker lifecycle | [helper/services](../../src/helper/services/) |
| Algorithms | Pass patterns, firmware execution, and verification | [algorithms](../../src/algorithms/) |
| Infrastructure | Observable properties, commands, DI, RAII, logging | [core](../../src/core/), [di](../../src/di/), [util](../../src/util/) |

Observable properties communicate state to views, and relay commands express
user actions with their availability. Service interfaces let ViewModel tests
substitute mocks without loading GTK widgets or opening devices.

`ViewModelTasks` runs blocking helper requests on a GLib pool with up to four
workers. A separate pool with up to two workers handles cancellation and plan
disposal while requests wait for authorization. **Stop and Close** prevents queued
starts and unmounts and requests cancellation of cancellable jobs. Cleanup skips
queued requests and lets in-flight calls and cleanup work finish without waiting
on GTK. It leaves accepted helper jobs running unless the user requested a stop.

Asynchronous ViewModel work uses weak references and marshals updates to the
main context. Views own their subscriptions and release them at destruction.
This matters because a service result can arrive after a window closes.

On the GUI main context, `WipeJobTracker` matches callbacks by device path and
plan ID. It reconciles helper snapshots with active jobs and remembers known
outcomes so reconnecting does not repeat a completion. Unknown outcomes can
be observed again. `WipeCertificateWriter` uses the confirmed plan, timing,
peak speed, and terminal verification result to export successful GUI jobs.
`MainViewModel` updates observables and presents the result to the user.

## A wipe's lifecycle

1. `WipeService` selects the algorithm and asks `WipePlanner` to capture
   the device identity, method, and scope. The client presents that plan
   and sends its one-shot ID after confirmation.
2. After asynchronous authorization, `WipePlanner` checks current mount
   state and compares the ordered target list with the confirmed plan.
3. `WipeOperationManager` rejects overlapping reservations and expired
   starts. It owns worker threads and routes cancellation by device path.
4. `WipeExecutor` claims each device exclusively, validates its generation
   and size, then runs the algorithm and reports progress. Software writes
   use synchronous device I/O.
5. Supported verification runs when requested. Successful non-rotational
   software wipes can then issue discard; unsupported discard is skipped.
6. Terminal progress reaches the client, which updates its state and writes a
   certificate when configured.

Each helper operation owns its worker and cancellation state. Independent
devices can run in parallel. Finished helper workers are joined rather than
detached, and exclusive claims remain held across the whole operation,
including hardware erase. The scope rules are explained in
[device scope](device_scope.md).

Disk enumeration comes from sysfs and mount information. SMART data uses
device-specific interfaces, with caching to avoid repeating expensive queries
on each UI refresh. Partitions inherit their parent's identity and health
record while keeping their own path, size, and mount state.

## Helper activation

The [D-Bus activation template](../../data/dbus/su.kidoz.storage_wiper.Helper.service.in)
selects `SystemdService=storage-wiper-helper.service`. On a systemd-enabled system
bus, an ordinary client request therefore starts the
[systemd unit](../../data/dbus/storage-wiper-helper.service.in), applying its
filesystem/device restrictions and journal logging. `Exec` remains the fallback
for bus implementations without systemd activation; that fallback does not apply
the unit's sandbox. Only one process can own the helper bus name.

The unit waits for helper shutdown without a timeout because firmware erase may
be impossible to interrupt. Package upgrades reload definitions but preserve a
running helper: checking open descriptors and then restarting has a race with
new operations. Restart after all operations finish to load the new executable.

See [install](../how_to/install.md) for setup and
[package upgrades](../how_to/package_archlinux.md#activate-an-upgraded-helper)
for changing the running helper after operations finish.

## Testing across the boundary

The project uses three complementary forms of testing:

- Unit tests exercise real algorithm code on temporary files and pipes, and use
  service mocks for ViewModel behavior.
- Simulated device-I/O tests run real service and algorithm code with wrapped
  system calls. The fake layer refuses unregistered `/dev/` paths.
- D-Bus client tests communicate over a private bus, checking actual variant
  encoding, decoding, and asynchronous callbacks.

Meson generates the helper’s introspection data and shared C++ bindings
from the published D-Bus XML. Compile-time checks cover record field counts
and nested progress signatures. Private bus tests exercise compatibility
with older helpers. See
[run checks](../how_to/run_checks.md).

## Progress visibility

The helper sends progress directly to the initiating D-Bus connection and to
connections authorized through `GetWipeJobs` while that job is active. Each
subscription covers only jobs present in that snapshot. Disconnecting ends
the subscription. Only the original connection can request cancellation,
subject to the wipe authorization check.

[Explanation](README.md) · [Documentation home](../README.md)
