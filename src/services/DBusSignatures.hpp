#pragma once

#include "DBusBindings.hpp"

#include <cstddef>
#include <string_view>

namespace dbus_signatures {

/**
 * @brief Number of basic type codes in a GVariant format string
 *
 * Container brackets, the array marker at the start, and the `&` borrow
 * prefix used on the parse side carry no value of their own and are skipped.
 */
[[nodiscard]] consteval auto type_code_count(std::string_view format) -> std::size_t {
    std::size_t count = 0;
    for (std::size_t i = 0; i < format.size(); ++i) {
        const char code = format[i];
        if (code == '(' || code == ')' || code == '&') {
            continue;
        }
        if (code == 'a' && i + 1 < format.size() && format[i + 1] == '(') {
            continue;  // array-of-tuple marker, not a value
        }
        ++count;
    }
    return count;
}

// --- GetDisks -----------------------------------------------------------------
//
// One record per block device, in this order:
//   s path            s model              s serial            x size_bytes
//   b is_removable    b is_ssd             s filesystem        b is_mounted
//   s mount_point     u smart_status       b smart_available   b smart_healthy
//   x power_on_hours  i reallocated_sectors i pending_sectors  i temperature_celsius
//   i uncorrectable_errors  i percentage_used  i available_spare_percent
//   i available_spare_threshold_percent  b is_partition  s parent_disk

inline constexpr std::size_t DISK_RECORD_FIELDS = 22;

/// Build form used by the helper with g_variant_builder_add
inline constexpr auto& DISK_RECORD = dbus_protocol::GetDisks::record;

/// Parse form used by the client with g_variant_iter_next (strings borrowed)
inline constexpr auto& DISK_RECORD_PARSE = dbus_protocol::GetDisks::record_parse;

/// Array type advertised in the introspection XML and used for the builder
inline constexpr auto& DISK_ARRAY = dbus_protocol::GetDisks::disks_type;

/// Complete method reply: a single-element tuple holding the array
inline constexpr auto& DISK_LIST_REPLY = dbus_protocol::GetDisks::reply_type;

// Additive v2 method: legacy GetDisks keeps its original wire contract.
inline constexpr unsigned int DISK_CONTRACT_VERSION = 2;
inline constexpr auto& DISK_RECORD_V2 = dbus_protocol::GetDisks2::record;
inline constexpr auto& DISK_RECORD_PARSE_V2 = dbus_protocol::GetDisks2::record_parse;
inline constexpr auto& DISK_ARRAY_V2 = dbus_protocol::GetDisks2::disks_type;
inline constexpr auto& DISK_LIST_REPLY_V2 = dbus_protocol::GetDisks2::reply_type;
static_assert(type_code_count(DISK_RECORD_V2) == DISK_RECORD_FIELDS + 2);
static_assert(type_code_count(DISK_RECORD_PARSE_V2) == DISK_RECORD_FIELDS + 2);

static_assert(type_code_count(DISK_RECORD) == DISK_RECORD_FIELDS,
              "GetDisks build format must name exactly one type code per field");
static_assert(type_code_count(DISK_RECORD_PARSE) == DISK_RECORD_FIELDS,
              "GetDisks parse format must match the build format field for field");
static_assert(std::string_view{DISK_ARRAY}.substr(1) == DISK_RECORD,
              "GetDisks array type must wrap the record");
static_assert(std::string_view{DISK_LIST_REPLY}.substr(1, sizeof(DISK_LIST_REPLY) - 3) ==
                  DISK_ARRAY,
              "GetDisks reply must wrap the array");

// --- GetDiskSMART -------------------------------------------------------------
//
//   b available  b healthy  x power_on_hours  i reallocated_sectors  i pending_sectors
//   i temperature_celsius  i uncorrectable_errors  i percentage_used
//   i available_spare_percent  i available_spare_threshold_percent  u status

inline constexpr auto& SMART_RECORD = dbus_protocol::GetDiskSMART::reply_type;
static_assert(type_code_count(SMART_RECORD) == 11);

// --- StartWipe / CancelWipe ---------------------------------------------------
inline constexpr auto& START_WIPE_REQUEST = dbus_protocol::StartWipe::request_type;
inline constexpr auto& START_WIPE_PARSE = dbus_protocol::StartWipe::request_parse;
inline constexpr auto& START_WIPE_REPLY = dbus_protocol::StartWipe::reply_type;
inline constexpr auto& START_WIPE_REPLY_PARSE = dbus_protocol::StartWipe::reply_parse;
inline constexpr auto& CANCEL_WIPE_REQUEST = dbus_protocol::CancelWipe::request_type;
inline constexpr auto& CANCEL_WIPE_PARSE = dbus_protocol::CancelWipe::request_parse;
inline constexpr auto& CANCEL_WIPE_REPLY = dbus_protocol::CancelWipe::reply_type;

// --- WipeProgress signal ------------------------------------------------------
//
//   s device_path  d percentage  i current_pass  i total_passes  s status
//   b is_complete  b has_error  s error_message  t bytes_written  t total_bytes
//   t speed_bytes_per_sec  x estimated_seconds_remaining  b verification_enabled
//   b verification_in_progress  b verification_passed  d verification_percentage
//   t bad_block_count

inline constexpr std::size_t WIPE_PROGRESS_FIELDS = 17;
inline constexpr auto& WIPE_PROGRESS = dbus_protocol::WipeProgress::payload_type;
inline constexpr auto& PREPARED_WIPE_COMPLETED = dbus_protocol::PreparedWipeCompleted::payload_type;
inline constexpr auto& PREPARED_WIPE_PROGRESS = dbus_protocol::PreparedWipeProgress::payload_type;
inline constexpr auto& WIPE_PROGRESS_PARSE = dbus_protocol::WipeProgress::payload_parse;

static_assert(std::string_view{WIPE_PROGRESS} ==
              dbus_protocol::PreparedWipeCompleted::progress_type);
static_assert(std::string_view{WIPE_PROGRESS} ==
              dbus_protocol::PreparedWipeProgress::progress_type);
static_assert(type_code_count(WIPE_PROGRESS) == WIPE_PROGRESS_FIELDS);
static_assert(type_code_count(WIPE_PROGRESS_PARSE) == WIPE_PROGRESS_FIELDS,
              "WipeProgress parse format must match the emit format field for field");

}  // namespace dbus_signatures
