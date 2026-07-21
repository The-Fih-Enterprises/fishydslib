/**
 * @file showcase_bot.c
 * @brief Command-driven showcase of FishyDsLib's bot-facing API
 *
 * Destructive moderation/resource mutations are intentionally not automatic.
 * The public client header remains the catalogue for those permission-gated
 * routes.
 */

#define BOT_NAME "fishydslib_showcase"
#define BOT_VERSION "1.1.0"
#define SHOWCASE_VISUAL_COMPONENT_COUNT ((size_t)20)
#define SHOWCASE_WELCOME_UPLOAD_NAME "aci-welcome.jpg"
#define SHOWCASE_WELCOME_IMAGE_MAX_SIZE ((size_t)25u * 1024u * 1024u)

#include "bot_config.h"

#include <errno.h>
#include <inttypes.h>
#include <yyjson.h>

#if !defined(_WIN32)
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "gw/dc_events.h"
#include "model/dc_interaction.h"

static volatile sig_atomic_t g_running = 1;

static void showcase_on_signal(int signal_number) {
    (void)signal_number;
    g_running = 0;
}

static dc_status_t showcase_load_id(const char* key, dc_snowflake_t* out) {
    char env_path[1024];
    char example_path[1024];
    dc_string_t value;
    dc_status_t st = DC_OK;
    if (!key || !out) return DC_ERROR_NULL_POINTER;
    if (!bot_build_env_paths(__FILE__, env_path, sizeof(env_path),
                             example_path, sizeof(example_path))) {
        return DC_ERROR_NOT_FOUND;
    }
    const char* paths[] = {env_path, example_path};
    st = dc_string_init(&value);
    if (st != DC_OK) return st;
    st = dc_env_get_with_fallback(key, paths, sizeof(paths) / sizeof(paths[0]),
                                  0u, &value);
    if (st == DC_OK && !bot_parse_snowflake(dc_string_cstr(&value), out)) {
        st = DC_ERROR_INVALID_PARAM;
    }
    dc_string_free(&value);
    return st;
}

static dc_status_t showcase_load_text(const char* key,
                                      char* out,
                                      size_t out_size) {
    char env_path[1024];
    char example_path[1024];
    dc_string_t value;
    dc_status_t st = DC_OK;
    size_t length = 0u;
    if (!key || !out) return DC_ERROR_NULL_POINTER;
    if (out_size == 0u) return DC_ERROR_INVALID_PARAM;
    if (!bot_build_env_paths(__FILE__, env_path, sizeof(env_path),
                             example_path, sizeof(example_path))) {
        return DC_ERROR_NOT_FOUND;
    }
    const char* paths[] = {env_path, example_path};
    st = dc_string_init(&value);
    if (st != DC_OK) return st;
    st = dc_env_get_with_fallback(key, paths, sizeof(paths) / sizeof(paths[0]),
                                  0u, &value);
    if (st == DC_OK) {
        length = dc_string_length(&value);
        if (length >= out_size) {
            st = DC_ERROR_BUFFER_TOO_SMALL;
        } else {
            memcpy(out, dc_string_cstr(&value), length + 1u);
        }
    }
    dc_string_free(&value);
    return st;
}

static dc_status_t showcase_load_u64(const char* key, uint64_t* out) {
    char value[64];
    char* end = NULL;
    unsigned long long parsed = 0u;
    dc_status_t st = DC_OK;
    if (!key || !out) return DC_ERROR_NULL_POINTER;
    st = showcase_load_text(key, value, sizeof(value));
    if (st != DC_OK) return st;
    errno = 0;
    parsed = strtoull(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0') {
        return DC_ERROR_INVALID_PARAM;
    }
    *out = (uint64_t)parsed;
    return DC_OK;
}

static dc_status_t showcase_welcome_image_path(char* out, size_t out_size) {
    static const char filename[] = "images(2).jpg";
    static const char fallback_directory[] = "examples/";
    const char* slash = NULL;
    size_t directory_length = 0u;
    size_t filename_length = sizeof(filename) - 1u;
    dc_status_t st = DC_OK;
    if (!out) return DC_ERROR_NULL_POINTER;
    if (out_size == 0u) return DC_ERROR_INVALID_PARAM;
    st = showcase_load_text("WELCOME_IMAGE_PATH", out, out_size);
    if (st == DC_OK) return DC_OK;
    slash = strrchr(__FILE__, '/');
    if (slash) {
        directory_length = (size_t)(slash - __FILE__) + 1u;
        if (directory_length + filename_length + 1u > out_size) {
            return DC_ERROR_BUFFER_TOO_SMALL;
        }
        memcpy(out, __FILE__, directory_length);
    } else {
        directory_length = sizeof(fallback_directory) - 1u;
        if (directory_length + filename_length + 1u > out_size) {
            return DC_ERROR_BUFFER_TOO_SMALL;
        }
        memcpy(out, fallback_directory, directory_length);
    }
    memcpy(out + directory_length, filename, filename_length + 1u);
    return DC_OK;
}

static dc_status_t showcase_read_welcome_image(void** data, size_t* size) {
    char path[1024];
    FILE* file = NULL;
    void* buffer = NULL;
    long length = 0;
    dc_status_t st = DC_OK;
    if (!data || !size) return DC_ERROR_NULL_POINTER;
    *data = NULL;
    *size = 0u;
    st = showcase_welcome_image_path(path, sizeof(path));
    if (st != DC_OK) return st;
    file = fopen(path, "rb");
    if (!file) return DC_ERROR_NOT_FOUND;
    if (fseek(file, (long)0, SEEK_END) != 0) st = DC_ERROR_UNKNOWN;
    if (st == DC_OK) {
        length = ftell(file);
        if (length <= 0 || (uintmax_t)length > SHOWCASE_WELCOME_IMAGE_MAX_SIZE) {
            st = DC_ERROR_INVALID_PARAM;
        }
    }
    if (st == DC_OK && fseek(file, (long)0, SEEK_SET) != 0) st = DC_ERROR_UNKNOWN;
    if (st == DC_OK) {
        buffer = malloc((size_t)length);
        if (!buffer) st = DC_ERROR_OUT_OF_MEMORY;
    }
    if (st == DC_OK &&
        fread(buffer, (size_t)1u, (size_t)length, file) != (size_t)length) {
        st = DC_ERROR_UNKNOWN;
    }
    if (fclose(file) != 0 && st == DC_OK) st = DC_ERROR_UNKNOWN;
    if (st != DC_OK) {
        free(buffer);
        return st;
    }
    *data = buffer;
    *size = (size_t)length;
    return DC_OK;
}

static dc_status_t showcase_send_text(dc_client_t* client,
                                      dc_snowflake_t channel_id,
                                      const char* text) {
    dc_message_payload_t payload;
    dc_component_t display = {0};
    dc_status_t st = DC_OK;
    if (!client || !text) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(&payload);
    if (st != DC_OK) return st;
    st = dc_component_v2_text_display_init(&display, text);
    if (st == DC_OK) st = dc_message_payload_add_component_move(&payload, &display);
    if (st == DC_OK) {
        st = dc_client_create_message_payload(client, channel_id, &payload, NULL);
    }
    dc_component_free(&display);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t showcase_send_error(dc_client_t* client,
                                       dc_snowflake_t channel_id,
                                       const char* operation,
                                       dc_status_t failure) {
    dc_string_t text;
    dc_status_t st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_string_printf(&text, "## Operation failed\n%s: **%s**",
                          operation ? operation : "unknown",
                          dc_status_string(failure));
    if (st == DC_OK) {
        st = showcase_send_text(client, channel_id, dc_string_cstr(&text));
    }
    dc_string_free(&text);
    return st;
}

typedef dc_status_t (*showcase_payload_builder_t)(dc_message_payload_t* payload);

static size_t showcase_payload_component_count(const dc_message_payload_t* payload);

static dc_status_t showcase_add_text_child(dc_component_t* parent,
                                           const char* content) {
    dc_component_t text = {0};
    dc_status_t st = DC_OK;
    if (!parent || !content) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_text_display_init(&text, content);
    if (st == DC_OK) st = dc_component_v2_add_child_move(parent, &text);
    dc_component_free(&text);
    return st;
}

static dc_status_t showcase_add_text_top(dc_message_payload_t* payload,
                                         const char* content) {
    dc_component_t text = {0};
    dc_status_t st = DC_OK;
    if (!payload || !content) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_text_display_init(&text, content);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &text);
    dc_component_free(&text);
    return st;
}

static dc_status_t showcase_add_separator_child(dc_component_t* parent,
                                                int divider,
                                                int spacing) {
    dc_component_t separator = {0};
    dc_status_t st = DC_OK;
    if (!parent) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_separator_init(&separator, divider, spacing);
    if (st == DC_OK) st = dc_component_v2_add_child_move(parent, &separator);
    dc_component_free(&separator);
    return st;
}

static dc_status_t showcase_add_button_child(dc_component_t* row,
                                             dc_button_style_t style,
                                             const char* label,
                                             const char* custom_id) {
    dc_component_t button = {0};
    dc_status_t st = DC_OK;
    if (!row || !label || !custom_id) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_button_init(&button, style, label, custom_id);
    if (st == DC_OK) st = dc_component_v2_add_child_move(row, &button);
    dc_component_free(&button);
    return st;
}

static dc_status_t showcase_add_link_child(dc_component_t* row,
                                           const char* label,
                                           const char* url) {
    dc_component_t button = {0};
    dc_status_t st = DC_OK;
    if (!row || !label || !url) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_link_button_init(&button, label, url);
    if (st == DC_OK) st = dc_component_v2_add_child_move(row, &button);
    dc_component_free(&button);
    return st;
}

static dc_status_t showcase_add_navigation(dc_component_t* container) {
    dc_component_t primary = {0};
    dc_component_t secondary = {0};
    dc_status_t st = DC_OK;
    if (!container) return DC_ERROR_NULL_POINTER;

    st = dc_component_v2_action_row_init(&primary);
    if (st == DC_OK) {
        st = showcase_add_button_child(&primary, DC_BUTTON_STYLE_PRIMARY,
                                       "Home", "c2:nav:home");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&primary, DC_BUTTON_STYLE_SECONDARY,
                                       "Layout", "c2:nav:layout");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&primary, DC_BUTTON_STYLE_SECONDARY,
                                       "Controls", "c2:nav:controls");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&primary, DC_BUTTON_STYLE_SECONDARY,
                                       "Gallery", "c2:nav:gallery");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&primary, DC_BUTTON_STYLE_SECONDARY,
                                       "Themes", "c2:nav:theme");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(container, &primary);

    if (st == DC_OK) st = dc_component_v2_action_row_init(&secondary);
    if (st == DC_OK) {
        st = showcase_add_button_child(&secondary, DC_BUTTON_STYLE_SUCCESS,
                                       "Workflow", "c2:nav:flow");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&secondary, DC_BUTTON_STYLE_DANGER,
                                       "40-component limit", "c2:nav:limits");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&secondary, DC_BUTTON_STYLE_PRIMARY,
                                       "Flagship UI", "c2:nav:beautiful");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&secondary, DC_BUTTON_STYLE_SECONDARY,
                                       "Visual UI", "c2:nav:visual");
    }
    if (st == DC_OK) {
        st = showcase_add_link_child(
            &secondary, "Discord reference",
            "https://discord.com/developers/docs/components/reference");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(container, &secondary);

    dc_component_free(&secondary);
    dc_component_free(&primary);
    return st;
}

typedef struct {
    char manufacturer[64];
    char model[128];
    char device[96];
    char os[160];
    char hostname[128];
    char kernel[160];
    char architecture[64];
    char cpu[192];
    unsigned int cpu_cores;
    double cpu_max_mhz;
    double load_1m;
    uint64_t memory_total_kib;
    uint64_t memory_available_kib;
    uint64_t process_rss_kib;
    uint64_t disk_total_bytes;
    uint64_t disk_available_bytes;
    double uptime_seconds;
} showcase_system_info_t;

static void showcase_copy_system_value(char* destination,
                                       size_t destination_size,
                                       const char* source) {
    size_t length = 0u;
    if (!destination || destination_size == 0u) return;
    destination[0] = '\0';
    if (!source) return;
    length = strlen(source);
    if (length >= destination_size) length = destination_size - 1u;
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static void showcase_trim_system_value(char* value) {
    char* first = value;
    size_t length = 0u;
    if (!value) return;
    while (*first == ' ' || *first == '\t') first++;
    if (first != value) memmove(value, first, strlen(first) + 1u);
    length = strlen(value);
    while (length > 0u &&
           (value[length - 1u] == ' ' || value[length - 1u] == '\t' ||
            value[length - 1u] == '\r' || value[length - 1u] == '\n')) {
        value[--length] = '\0';
    }
    if (length >= 2u &&
        ((value[0] == '"' && value[length - 1u] == '"') ||
         (value[0] == '\'' && value[length - 1u] == '\''))) {
        memmove(value, value + 1u, length - 2u);
        value[length - 2u] = '\0';
    }
}

static int showcase_read_first_line(const char* path,
                                    char* out,
                                    size_t out_size) {
    FILE* file = NULL;
    if (!path || !out || out_size == 0u) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    out[0] = '\0';
    if (!fgets(out, (int)out_size, file)) out[0] = '\0';
    (void)fclose(file);
    showcase_trim_system_value(out);
    return out[0] != '\0';
}

static int showcase_read_key_value(const char* path,
                                   const char* key,
                                   char separator,
                                   char* out,
                                   size_t out_size) {
    FILE* file = NULL;
    char line[512];
    size_t key_length = 0u;
    int found = 0;
    if (!path || !key || !out || out_size == 0u) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    key_length = strlen(key);
    while (fgets(line, (int)sizeof(line), file)) {
        char* value = NULL;
        if (strncmp(line, key, key_length) != 0) continue;
        value = line + key_length;
        while (*value == ' ' || *value == '\t') value++;
        if (*value != separator) continue;
        value++;
        showcase_copy_system_value(out, out_size, value);
        showcase_trim_system_value(out);
        found = out[0] != '\0';
        break;
    }
    (void)fclose(file);
    return found;
}

#if defined(__ANDROID__)
static int showcase_android_property(const char* name,
                                     char* out,
                                     size_t out_size) {
    char value[PROP_VALUE_MAX];
    int length = 0;
    if (!name || !out || out_size == 0u) return 0;
    length = __system_property_get(name, value);
    if (length <= 0) {
        out[0] = '\0';
        return 0;
    }
    showcase_copy_system_value(out, out_size, value);
    showcase_trim_system_value(out);
    return out[0] != '\0';
}
#endif

static void showcase_read_memory_info(showcase_system_info_t* info) {
    FILE* file = NULL;
    char line[256];
    if (!info) return;
    file = fopen("/proc/meminfo", "rb");
    if (!file) return;
    while (fgets(line, (int)sizeof(line), file)) {
        uint64_t value = 0u;
        if (sscanf(line, "MemTotal: %" SCNu64 " kB", &value) == 1) {
            info->memory_total_kib = value;
        } else if (sscanf(line, "MemAvailable: %" SCNu64 " kB", &value) == 1) {
            info->memory_available_kib = value;
        }
    }
    (void)fclose(file);

    file = fopen("/proc/self/status", "rb");
    if (!file) return;
    while (fgets(line, (int)sizeof(line), file)) {
        uint64_t value = 0u;
        if (sscanf(line, "VmRSS: %" SCNu64 " kB", &value) == 1) {
            info->process_rss_kib = value;
            break;
        }
    }
    (void)fclose(file);
}

static void showcase_read_cpu_info(showcase_system_info_t* info) {
    char value[192];
    if (!info) return;
#if defined(__ANDROID__)
    {
        char vendor[64];
        char model[128];
        int has_vendor = showcase_android_property(
            "ro.soc.manufacturer", vendor, sizeof(vendor));
        int has_model = showcase_android_property(
            "ro.soc.model", model, sizeof(model));
        if (has_vendor && has_model) {
            (void)snprintf(info->cpu, sizeof(info->cpu), "%s %s", vendor, model);
        } else if (has_model) {
            showcase_copy_system_value(info->cpu, sizeof(info->cpu), model);
        }
    }
#endif
    if (info->cpu[0] == '\0' &&
        showcase_read_key_value("/proc/cpuinfo", "Hardware", ':',
                                value, sizeof(value))) {
        showcase_copy_system_value(info->cpu, sizeof(info->cpu), value);
    }
    if (info->cpu[0] == '\0' &&
        showcase_read_key_value("/proc/cpuinfo", "model name", ':',
                                value, sizeof(value))) {
        showcase_copy_system_value(info->cpu, sizeof(info->cpu), value);
    }
    if (info->cpu[0] == '\0' &&
        showcase_read_key_value("/proc/cpuinfo", "Processor", ':',
                                value, sizeof(value))) {
        showcase_copy_system_value(info->cpu, sizeof(info->cpu), value);
    }
#if !defined(_WIN32)
    {
        long cores = sysconf(_SC_NPROCESSORS_ONLN);
        if (cores > 0) info->cpu_cores = (unsigned int)cores;
    }
#endif
    for (unsigned int core = 0u; core < info->cpu_cores; core++) {
        char path[128];
        char frequency[64];
        char* end = NULL;
        unsigned long kilohertz = 0ul;
        int written = snprintf(
            path, sizeof(path),
            "/sys/devices/system/cpu/cpu%u/cpufreq/cpuinfo_max_freq", core);
        if (written < 0 || (size_t)written >= sizeof(path) ||
            !showcase_read_first_line(path, frequency, sizeof(frequency))) {
            continue;
        }
        errno = 0;
        kilohertz = strtoul(frequency, &end, 10);
        if (errno == 0 && end != frequency && *end == '\0' &&
            (double)kilohertz / 1000.0 > info->cpu_max_mhz) {
            info->cpu_max_mhz = (double)kilohertz / 1000.0;
        }
    }
}

static void showcase_collect_system_info(showcase_system_info_t* info) {
    char value[192];
    if (!info) return;
    memset(info, 0, sizeof(*info));
    showcase_copy_system_value(info->manufacturer, sizeof(info->manufacturer),
                               "Unknown manufacturer");
    showcase_copy_system_value(info->model, sizeof(info->model), "Unknown device");
    showcase_copy_system_value(info->device, sizeof(info->device), "unknown");
    showcase_copy_system_value(info->os, sizeof(info->os), "Unknown OS");
    showcase_copy_system_value(info->hostname, sizeof(info->hostname), "unknown");
    showcase_copy_system_value(info->kernel, sizeof(info->kernel), "unknown");
    showcase_copy_system_value(info->architecture, sizeof(info->architecture),
                               "unknown");
    showcase_copy_system_value(info->cpu, sizeof(info->cpu), "Unknown CPU");

#if !defined(_WIN32)
    {
        struct utsname system_name;
        struct statvfs disk;
        if (uname(&system_name) == 0) {
            showcase_copy_system_value(info->hostname, sizeof(info->hostname),
                                       system_name.nodename);
            showcase_copy_system_value(info->architecture,
                                       sizeof(info->architecture),
                                       system_name.machine);
            (void)snprintf(info->kernel, sizeof(info->kernel), "%s %s",
                           system_name.sysname, system_name.release);
        }
        if (statvfs(".", &disk) == 0) {
            info->disk_total_bytes =
                (uint64_t)disk.f_blocks * (uint64_t)disk.f_frsize;
            info->disk_available_bytes =
                (uint64_t)disk.f_bavail * (uint64_t)disk.f_frsize;
        }
    }
#endif

#if defined(__ANDROID__)
    if (showcase_android_property("ro.product.manufacturer",
                                  value, sizeof(value))) {
        showcase_copy_system_value(info->manufacturer,
                                   sizeof(info->manufacturer), value);
    }
    if (showcase_android_property("ro.product.model", value, sizeof(value))) {
        showcase_copy_system_value(info->model, sizeof(info->model), value);
    }
    if (showcase_android_property("ro.product.device", value, sizeof(value))) {
        showcase_copy_system_value(info->device, sizeof(info->device), value);
    }
    {
        char release[64];
        char api[32];
        int has_release = showcase_android_property(
            "ro.build.version.release", release, sizeof(release));
        int has_api = showcase_android_property(
            "ro.build.version.sdk", api, sizeof(api));
        if (has_release && has_api) {
            (void)snprintf(info->os, sizeof(info->os), "Android %s (API %s)",
                           release, api);
        } else if (has_release) {
            (void)snprintf(info->os, sizeof(info->os), "Android %s", release);
        }
    }
#else
    if (showcase_read_key_value("/etc/os-release", "PRETTY_NAME", '=',
                                value, sizeof(value))) {
        showcase_copy_system_value(info->os, sizeof(info->os), value);
    }
    if (showcase_read_first_line("/sys/devices/virtual/dmi/id/sys_vendor",
                                 value, sizeof(value))) {
        showcase_copy_system_value(info->manufacturer,
                                   sizeof(info->manufacturer), value);
    }
    if (showcase_read_first_line("/sys/devices/virtual/dmi/id/product_name",
                                 value, sizeof(value)) ||
        showcase_read_first_line("/sys/firmware/devicetree/base/model",
                                 value, sizeof(value))) {
        showcase_copy_system_value(info->model, sizeof(info->model), value);
    }
#endif

    showcase_copy_system_value(info->cpu, sizeof(info->cpu), "");
    showcase_read_cpu_info(info);
    if (info->cpu[0] == '\0') {
        showcase_copy_system_value(info->cpu, sizeof(info->cpu), "Unknown CPU");
    }
    showcase_read_memory_info(info);
    if (showcase_read_first_line("/proc/uptime", value, sizeof(value))) {
        char* end = NULL;
        errno = 0;
        info->uptime_seconds = strtod(value, &end);
        if (errno != 0 || end == value) info->uptime_seconds = 0.0;
    }
    if (showcase_read_first_line("/proc/loadavg", value, sizeof(value))) {
        char* end = NULL;
        errno = 0;
        info->load_1m = strtod(value, &end);
        if (errno != 0 || end == value) info->load_1m = 0.0;
    }
}

static void showcase_format_bytes(uint64_t bytes, char* out, size_t out_size) {
    static const char* const units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double value = (double)bytes;
    size_t unit = 0u;
    if (!out || out_size == 0u) return;
    while (value >= 1024.0 && unit + 1u < sizeof(units) / sizeof(units[0])) {
        value /= 1024.0;
        unit++;
    }
    (void)snprintf(out, out_size, value >= 10.0 ? "%.1f %s" : "%.2f %s",
                   value, units[unit]);
}

static void showcase_format_uptime(double seconds, char* out, size_t out_size) {
    uint64_t total_minutes = seconds > 0.0 ? (uint64_t)(seconds / 60.0) : 0u;
    uint64_t days = total_minutes / (24u * 60u);
    uint64_t hours = (total_minutes / 60u) % 24u;
    uint64_t minutes = total_minutes % 60u;
    if (!out || out_size == 0u) return;
    if (days > 0u) {
        (void)snprintf(out, out_size, "%" PRIu64 "d %" PRIu64 "h %" PRIu64 "m",
                       days, hours, minutes);
    } else {
        (void)snprintf(out, out_size, "%" PRIu64 "h %" PRIu64 "m",
                       hours, minutes);
    }
}

static dc_status_t showcase_build_device(dc_message_payload_t* payload) {
    showcase_system_info_t info;
    dc_component_t container = {0};
    dc_component_t row = {0};
    dc_string_t hardware = {0};
    dc_string_t resources = {0};
    dc_string_t software = {0};
    char memory_used[32];
    char memory_total[32];
    char process_memory[32];
    char disk_used[32];
    char disk_total[32];
    char uptime[48];
    uint64_t used_memory_kib = 0u;
    uint64_t used_disk_bytes = 0u;
    double memory_percent = 0.0;
    double disk_percent = 0.0;
    dc_status_t st = DC_OK;
#if defined(__clang__)
    const char* compiler = "Clang " __clang_version__;
#elif defined(__GNUC__)
    const char* compiler = "GCC " __VERSION__;
#else
    const char* compiler = "Unknown compiler";
#endif
    if (!payload) return DC_ERROR_NULL_POINTER;

    showcase_collect_system_info(&info);
    used_memory_kib = info.memory_total_kib >= info.memory_available_kib
                          ? info.memory_total_kib - info.memory_available_kib
                          : 0u;
    used_disk_bytes = info.disk_total_bytes >= info.disk_available_bytes
                          ? info.disk_total_bytes - info.disk_available_bytes
                          : 0u;
    if (info.memory_total_kib > 0u) {
        memory_percent = (double)used_memory_kib * 100.0 /
                         (double)info.memory_total_kib;
    }
    if (info.disk_total_bytes > 0u) {
        disk_percent = (double)used_disk_bytes * 100.0 /
                       (double)info.disk_total_bytes;
    }
    showcase_format_bytes(used_memory_kib * 1024u,
                          memory_used, sizeof(memory_used));
    showcase_format_bytes(info.memory_total_kib * 1024u,
                          memory_total, sizeof(memory_total));
    showcase_format_bytes(info.process_rss_kib * 1024u,
                          process_memory, sizeof(process_memory));
    showcase_format_bytes(used_disk_bytes, disk_used, sizeof(disk_used));
    showcase_format_bytes(info.disk_total_bytes, disk_total, sizeof(disk_total));
    showcase_format_uptime(info.uptime_seconds, uptime, sizeof(uptime));

    st = dc_string_init(&hardware);
    if (st == DC_OK) st = dc_string_init(&resources);
    if (st == DC_OK) st = dc_string_init(&software);
    if (st == DC_OK) {
        st = dc_string_printf(
            &hardware,
            "## %s %s\n"
            "-# Device `%s` • Host `%s`\n\n"
            "**CPU**  %s\n"
            "**Cores**  %u online%s",
            info.manufacturer, info.model, info.device, info.hostname,
            info.cpu, info.cpu_cores,
            info.cpu_max_mhz > 0.0 ? " • frequency detected" : "");
    }
    if (st == DC_OK && info.cpu_max_mhz > 0.0) {
        st = dc_string_append_printf(&hardware, "\n**Peak clock**  %.0f MHz",
                                     info.cpu_max_mhz);
    }
    if (st == DC_OK) {
        st = dc_string_printf(
            &resources,
            "### Resources\n"
            "**Memory**  %s / %s  `%.1f%%`\n"
            "**Bot RSS**  %s\n"
            "**Storage**  %s / %s  `%.1f%%`\n"
            "**Load**  %.2f (1 min)",
            memory_used, memory_total, memory_percent, process_memory,
            disk_used, disk_total, disk_percent, info.load_1m);
    }
    if (st == DC_OK) {
        st = dc_string_printf(
            &software,
            "### Software\n"
            "**OS**  %s\n"
            "**Kernel**  %s\n"
            "**Architecture**  %s • %s-endian\n"
            "**System uptime**  %s\n"
            "**Bot**  %s %s • C17\n"
            "**Compiler**  %s",
            info.os, info.kernel, info.architecture,
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
            "big",
#else
            "little",
#endif
            uptime, BOT_NAME, BOT_VERSION, compiler);
    }

    if (st == DC_OK) st = dc_message_payload_init_components_v2(payload);
    if (st == DC_OK) {
        st = showcase_add_text_top(
            payload,
            "# Device report\n-# Live host telemetry, rendered with Components V2.");
    }
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0x57F287u);
    if (st == DC_OK) {
        st = showcase_add_text_child(&container, dc_string_cstr(&hardware));
    }
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(&container, dc_string_cstr(&resources));
    }
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(&container, dc_string_cstr(&software));
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Refresh", "c2:device:refresh");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Home", "c2:nav:home");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);

    dc_string_free(&software);
    dc_string_free(&resources);
    dc_string_free(&hardware);
    dc_component_free(&row);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_panel(dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t section = {0};
    dc_component_t thumbnail = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;

    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# FishyDsLib Components V2 Lab\n"
        "A typed, validated gallery built over the low-level C17 wire model.");

    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0x5865F2u);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "## Pick a demonstration\n"
            "Every page below is also available as a prefix command.");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "`!c2layout` `!c2controls` `!c2gallery` `!c2theme`\n"
            "`!c2flow` `!c2limits` `!c2bt` `!c2ui` `!device` `!welcome`");
    }
    if (st == DC_OK) {
        st = dc_component_v2_thumbnail_init(
            &thumbnail, "https://cdn.discordapp.com/embed/avatars/0.png");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &thumbnail);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 2);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "**Typed by default.** Builders enforce component placement, limits, "
            "identifier uniqueness, safe ownership transfer, and mention-safe payloads.");
    }
    if (st == DC_OK) st = showcase_add_navigation(&container);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);

    dc_component_free(&thumbnail);
    dc_component_free(&section);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_layout(dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t section = {0};
    dc_component_t thumbnail = {0};
    dc_component_t action = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Layout composition\nSections, accessories, separators, and nested container children.");
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0x8B5CF6u);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(&section, "## Release 0.1 — typed composition");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "- One to three Text Displays per Section\n"
            "- Thumbnail or Button accessory\n"
            "- Ownership moves only after validation");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section, "The thumbnail is an unfurled-media component, not an embed.");
    }
    if (st == DC_OK) {
        st = dc_component_v2_thumbnail_init(
            &thumbnail, "https://cdn.discordapp.com/embed/avatars/3.png");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &thumbnail);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 2);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "### Separator variants\n"
            "The divider above uses large spacing; the invisible spacer below uses small spacing.");
    }
    if (st == DC_OK) st = showcase_add_separator_child(&container, 0, 1);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "### Button accessory\nA Section can make one contextual action visually prominent.");
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &action, DC_BUTTON_STYLE_PRIMARY, "Inspect", "c2:layout:inspect");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &action);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) st = showcase_add_navigation(&container);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&action);
    dc_component_free(&thumbnail);
    dc_component_free(&section);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_add_select_row(dc_component_t* container,
                                           dc_component_t* select) {
    dc_component_t row = {0};
    dc_status_t st = DC_OK;
    if (!container || !select) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&row, select);
    if (st == DC_OK) st = dc_component_v2_add_child_move(container, &row);
    dc_component_free(&row);
    return st;
}

static dc_status_t showcase_build_controls(dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t row = {0};
    dc_component_t select = {0};
    dc_component_t disabled_button = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Interactive controls\nButtons and every message-select family supported by Discord.");
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0x57F287u);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "## Button styles\nPrimary, secondary, success, danger, and link in one valid row.");
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Primary", "c2:button:primary");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Secondary", "c2:button:secondary");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Success", "c2:button:success");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_DANGER,
                                       "Danger", "c2:button:danger");
    }
    if (st == DC_OK) {
        st = showcase_add_link_child(
            &row, "Reference", "https://discord.com/developers/docs/components/reference#button");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Open modal", "showcase:modal");
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &disabled_button, DC_BUTTON_STYLE_SECONDARY,
            "Disabled state", "c2:button:disabled");
    }
    if (st == DC_OK) st = dc_component_v2_set_disabled(&disabled_button, 1);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&row, &disabled_button);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "## Select menus\nString values stay typed at construction; entity selections preserve values and resolved JSON.");
    }

    if (st == DC_OK) st = dc_component_v2_string_select_init(&select, "c2:select:stack");
    if (st == DC_OK) st = dc_component_v2_set_placeholder(&select, "Choose one to three layers");
    if (st == DC_OK) st = dc_component_v2_set_select_range(&select, 1, 3);
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "High-level payloads", "payloads", "Validated composition", 1);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Wire models", "models", "Typed Discord objects", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Raw JSON", "json", "Explicit escape hatch", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "REST", "rest", "Rate-limit-aware routes", 0);
    }
    if (st == DC_OK) st = showcase_add_select_row(&container, &select);

    if (st == DC_OK) {
        st = dc_component_v2_auto_select_init(
            &select, DC_COMPONENT_TYPE_USER_SELECT, "c2:select:user");
    }
    if (st == DC_OK) st = dc_component_v2_set_placeholder(&select, "Select up to two users");
    if (st == DC_OK) st = dc_component_v2_set_select_range(&select, 0, 2);
    if (st == DC_OK) st = showcase_add_select_row(&container, &select);

    if (st == DC_OK) {
        st = dc_component_v2_auto_select_init(
            &select, DC_COMPONENT_TYPE_ROLE_SELECT, "c2:select:role");
    }
    if (st == DC_OK) st = dc_component_v2_set_placeholder(&select, "Select a role");
    if (st == DC_OK) st = showcase_add_select_row(&container, &select);

    if (st == DC_OK) {
        st = dc_component_v2_auto_select_init(
            &select, DC_COMPONENT_TYPE_MENTIONABLE_SELECT, "c2:select:mentionable");
    }
    if (st == DC_OK) st = dc_component_v2_set_placeholder(&select, "Select users or roles");
    if (st == DC_OK) st = dc_component_v2_set_select_range(&select, 0, 3);
    if (st == DC_OK) st = showcase_add_select_row(&container, &select);

    if (st == DC_OK) {
        st = dc_component_v2_auto_select_init(
            &select, DC_COMPONENT_TYPE_CHANNEL_SELECT, "c2:select:channel");
    }
    if (st == DC_OK) st = dc_component_v2_set_placeholder(&select, "Select a text or voice channel");
    if (st == DC_OK) {
        st = dc_component_v2_channel_select_add_channel_type(
            &select, DC_CHANNEL_TYPE_GUILD_TEXT);
    }
    if (st == DC_OK) {
        st = dc_component_v2_channel_select_add_channel_type(
            &select, DC_CHANNEL_TYPE_GUILD_VOICE);
    }
    if (st == DC_OK) st = showcase_add_select_row(&container, &select);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) st = showcase_add_navigation(&container);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&disabled_button);
    dc_component_free(&select);
    dc_component_free(&row);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_gallery(dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t gallery = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Media Gallery\nTen typed media items—the maximum accepted by one gallery.");
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0xEB459Eu);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "Each item owns an unfurled URL, optional description, and spoiler state. "
            "The final tile demonstrates per-item spoilers.");
    }
    if (st == DC_OK) st = dc_component_v2_media_gallery_init(&gallery);
    for (size_t i = 0; st == DC_OK && i < DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS; i++) {
        char url[96];
        char description[64];
        int written = snprintf(url, sizeof(url),
                               "https://cdn.discordapp.com/embed/avatars/%zu.png", i % 6u);
        if (written < 0 || (size_t)written >= sizeof(url)) {
            st = DC_ERROR_INVALID_STATE;
            break;
        }
        written = snprintf(description, sizeof(description),
                           "Gallery item %zu of %u", i + 1u,
                           (unsigned)DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS);
        if (written < 0 || (size_t)written >= sizeof(description)) {
            st = DC_ERROR_INVALID_STATE;
            break;
        }
        st = dc_component_v2_gallery_add_item(
            &gallery, url, description,
            i + 1u == DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS);
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &gallery);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) st = showcase_add_navigation(&container);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&gallery);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_add_theme_card(dc_message_payload_t* payload,
                                           uint32_t color,
                                           const char* title,
                                           const char* body,
                                           int spoiler) {
    dc_component_t container = {0};
    dc_status_t st = DC_OK;
    if (!payload || !title || !body) return DC_ERROR_NULL_POINTER;
    st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, color);
    if (st == DC_OK && spoiler) st = dc_component_v2_set_spoiler(&container, 1);
    if (st == DC_OK) st = showcase_add_text_child(&container, title);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) st = showcase_add_text_child(&container, body);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&container);
    return st;
}

static dc_status_t showcase_build_theme(dc_message_payload_t* payload) {
    dc_component_t nav = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Container themes\nAccent colors communicate hierarchy without relying on embeds.");
    if (st == DC_OK) {
        st = showcase_add_theme_card(
            payload, 0x5865F2u, "## Information",
            "Blurple works well for neutral product information and navigation.", 0);
    }
    if (st == DC_OK) {
        st = showcase_add_theme_card(
            payload, 0x57F287u, "## Success",
            "Green communicates a completed operation or healthy state.", 0);
    }
    if (st == DC_OK) {
        st = showcase_add_theme_card(
            payload, 0xFEE75Cu, "## Attention",
            "Gold highlights information that deserves review without implying failure.", 0);
    }
    if (st == DC_OK) {
        st = showcase_add_theme_card(
            payload, 0xED4245u, "## Spoiler-protected danger card",
            "This entire red container was hidden behind Discord's spoiler treatment.", 1);
    }
    if (st == DC_OK) st = dc_component_v2_container_init(&nav);
    if (st == DC_OK) st = showcase_add_navigation(&nav);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &nav);
    dc_component_free(&nav);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_beautiful(dc_message_payload_t* payload) {
    dc_component_t hero = {0};
    dc_component_t system = {0};
    dc_component_t discover = {0};
    dc_component_t section = {0};
    dc_component_t accessory = {0};
    dc_component_t row = {0};
    dc_component_t select = {0};
    dc_component_t gallery = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;

    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# ✦ Fishy Control Center\n"
        "-# A production-style interface composed entirely with typed Components V2.");

    if (st == DC_OK) st = dc_component_v2_container_init(&hero);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&hero, 0x5865F2u);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(&section, "## Welcome back, developer");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "Your workspace is healthy and ready. Explore the library, inspect live "
            "systems, or tailor the experience without leaving this message.");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "`● ONLINE`  •  Discord API v10  •  C17  •  Typed + validated");
    }
    if (st == DC_OK) {
        st = dc_component_v2_thumbnail_init(
            &accessory, "https://cdn.discordapp.com/embed/avatars/0.png");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&hero, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&hero, 1, 2);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &hero,
            "### Workspace snapshot\n"
            "**7** showcase views  •  **9** test suites  •  **40** component budget  •  **0** raw message JSON");
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Overview", "c2:bt:overview");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Activity", "c2:bt:activity");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Quick tools", "c2:bt:tools");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Preferences", "c2:bt:preferences");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&hero, &row);
    if (st == DC_OK) {
        st = dc_component_v2_string_select_init(&select, "c2:select:bt-workspace");
    }
    if (st == DC_OK) {
        st = dc_component_v2_set_placeholder(&select, "Jump to a workspace area");
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Components", "components", "Layouts, controls, and media", 1);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Gateway", "gateway", "Events, sessions, and presence", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "REST models", "models", "Guilds, channels, members, and roles", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Automation", "automation", "Commands and interaction workflows", 0);
    }
    if (st == DC_OK) st = showcase_add_select_row(&hero, &select);
    if (st == DC_OK) st = showcase_add_separator_child(&hero, 0, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &hero,
            "-# Tip: controls answer ephemerally; navigation and workflow actions update the source message in place.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &hero);

    if (st == DC_OK) st = dc_component_v2_container_init(&system);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&system, 0x57F287u);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &system,
            "## System health\n-# Important signals are visible at a glance; details stay one click away.");
    }
    if (st == DC_OK) st = showcase_add_separator_child(&system, 1, 1);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "**Gateway**  —  Healthy\nHeartbeat active • session resumable • events flowing");
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &accessory, DC_BUTTON_STYLE_SUCCESS, "Details", "c2:bt:gateway-health");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&system, &section);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "**REST & rate limits**  —  Ready\nTyped routes • bucket-aware transport • raw escape hatch available");
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &accessory, DC_BUTTON_STYLE_PRIMARY, "Inspect", "c2:bt:rest-health");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&system, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&system, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &system,
            "-# Local validation runs before every network request. Mention parsing is disabled unless explicitly enabled.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &system);

    if (st == DC_OK) st = dc_component_v2_container_init(&discover);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&discover, 0xEB459Eu);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &discover,
            "## Discover\nA compact visual break followed by one focused learning path.");
    }
    if (st == DC_OK) st = dc_component_v2_media_gallery_init(&gallery);
    if (st == DC_OK) {
        st = dc_component_v2_gallery_add_item(
            &gallery, "https://cdn.discordapp.com/embed/avatars/1.png",
            "Compose with typed layout primitives", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_gallery_add_item(
            &gallery, "https://cdn.discordapp.com/embed/avatars/2.png",
            "Respond through validated interactions", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_gallery_add_item(
            &gallery, "https://cdn.discordapp.com/embed/avatars/5.png",
            "Drop to raw JSON only when needed", 0);
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&discover, &gallery);
    if (st == DC_OK) st = showcase_add_separator_child(&discover, 1, 2);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "### Design with confidence\nRead Discord's component rules beside FishyDsLib's validated builders.");
    }
    if (st == DC_OK) {
        st = dc_component_v2_link_button_init(
            &accessory, "Open guide",
            "https://discord.com/developers/docs/components/reference");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&discover, &section);
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Refresh", "c2:bt:refresh");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Customize", "c2:bt:customize");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "All demos", "c2:nav:home");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&discover, &row);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &discover);

    if (st == DC_OK &&
        showcase_payload_component_count(payload) != DC_COMPONENTS_V2_MAX_TOTAL) {
        st = DC_ERROR_INVALID_STATE;
    }
    dc_component_free(&gallery);
    dc_component_free(&select);
    dc_component_free(&row);
    dc_component_free(&accessory);
    dc_component_free(&section);
    dc_component_free(&discover);
    dc_component_free(&system);
    dc_component_free(&hero);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_visual(dc_message_payload_t* payload) {
    dc_component_t gallery = {0};
    dc_component_t card = {0};
    dc_component_t section = {0};
    dc_component_t thumbnail = {0};
    dc_component_t row = {0};
    dc_component_t select = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;

    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Into the Blue\n"
        "-# A visual-first Components V2 experience designed with restraint.");

    if (st == DC_OK) st = dc_component_v2_media_gallery_init(&gallery);
    if (st == DC_OK) {
        st = dc_component_v2_gallery_add_item(
            &gallery,
            "https://images.unsplash.com/photo-1689934902196-961921798b37"
            "?auto=format&fit=crop&w=1400&q=85",
            "Sunlight filtering across a vivid coral reef filled with small fish.",
            0);
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &gallery);

    if (st == DC_OK) st = dc_component_v2_container_init(&card);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&card, 0x27C2D1u);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &card,
            "## Moonlit Reef\n"
            "*A quiet night dive through warm currents, living color, and open water.*");
    }
    if (st == DC_OK) st = showcase_add_separator_child(&card, 1, 2);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "### Saturday · 20:00\n"
            "**Cozumel, Mexico**  •  90 minutes  •  Small group");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "Meet at the south pier at sunset. Equipment, guide, and underwater "
            "photography are included.");
    }
    if (st == DC_OK) {
        st = dc_component_v2_thumbnail_init(
            &thumbnail,
            "https://images.unsplash.com/photo-1647020756355-51c770486318"
            "?auto=format&fit=crop&w=600&q=80");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &thumbnail);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&card, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&card, 0, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &card,
            "**4 places remaining**\n"
            "-# Free cancellation until 18:00 on the day before departure.");
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Reserve a place", "c2:ui:reserve");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "View itinerary", "c2:ui:itinerary");
    }
    if (st == DC_OK) {
        st = showcase_add_link_child(
            &row, "Photography",
            "https://unsplash.com/photos/an-underwater-view-of-a-coral-reef-with-fish-sVU0CW1RVCA");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "All demos", "c2:nav:home");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&card, &row);

    if (st == DC_OK) {
        st = dc_component_v2_string_select_init(&select, "c2:select:ui-session");
    }
    if (st == DC_OK) {
        st = dc_component_v2_set_placeholder(&select, "Choose a departure");
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Sunset · 18:30", "sunset", "Soft light · relaxed pace", 0);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Moonlight · 20:00", "moonlight", "The featured night dive", 1);
    }
    if (st == DC_OK) {
        st = dc_component_v2_select_add_option(
            &select, "Private · 21:30", "private", "Your group · your route", 0);
    }
    if (st == DC_OK) st = showcase_add_select_row(&card, &select);
    if (st == DC_OK) st = showcase_add_separator_child(&card, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &card,
            "-# Demonstration only · no booking or payment is performed.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &card);
    if (st == DC_OK &&
        showcase_payload_component_count(payload) != SHOWCASE_VISUAL_COMPONENT_COUNT) {
        st = DC_ERROR_INVALID_STATE;
    }

    dc_component_free(&select);
    dc_component_free(&row);
    dc_component_free(&thumbnail);
    dc_component_free(&section);
    dc_component_free(&card);
    dc_component_free(&gallery);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

typedef struct {
    char server_name[64];
    int32_t member_count;
    int32_t presence_count;
    uint64_t last_refresh_ms;
    int counts_valid;
} showcase_welcome_snapshot_t;

static void showcase_welcome_snapshot(bot_ctx_t* ctx,
                                      showcase_welcome_snapshot_t* snapshot) {
    if (!snapshot) return;
    memset(snapshot, 0, sizeof(*snapshot));
    memcpy(snapshot->server_name, "ACI", sizeof("ACI"));
    if (!ctx) return;
    if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
    if (ctx->welcome_server_name[0] != '\0') {
        (void)snprintf(snapshot->server_name, sizeof(snapshot->server_name), "%s",
                       ctx->welcome_server_name);
    }
    snapshot->member_count = ctx->welcome_member_count;
    snapshot->presence_count = ctx->welcome_presence_count;
    snapshot->last_refresh_ms = ctx->welcome_last_refresh_ms;
    snapshot->counts_valid = ctx->welcome_counts_valid;
    if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);
}

static dc_status_t showcase_build_welcome_landing(
    dc_message_payload_t* payload,
    const showcase_welcome_snapshot_t* snapshot) {
    static const char* const coral_image =
        "attachment://" SHOWCASE_WELCOME_UPLOAD_NAME;
    dc_component_t hero = {0};
    dc_component_t gallery = {0};
    dc_component_t info = {0};
    dc_component_t row = {0};
    dc_component_t partnerships = {0};
    dc_component_t section = {0};
    dc_component_t accessory = {0};
    dc_component_t community = {0};
    dc_string_t title = {0};
    dc_string_t counts = {0};
    dc_string_t refreshed = {0};
    dc_status_t st = DC_OK;
    const char* server_name = "ACI";
    if (!payload || !snapshot) return DC_ERROR_NULL_POINTER;
    if (snapshot->server_name[0] != '\0') server_name = snapshot->server_name;

    st = dc_message_payload_init_components_v2(payload);
    if (st == DC_OK) st = dc_string_init(&title);
    if (st == DC_OK) st = dc_string_init(&counts);
    if (st == DC_OK) st = dc_string_init(&refreshed);
    if (st == DC_OK) st = dc_component_v2_container_init(&hero);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&hero, 0x22B8CFu);
    if (st == DC_OK) st = dc_component_v2_media_gallery_init(&gallery);
    if (st == DC_OK) {
        st = dc_component_v2_gallery_add_item(
            &gallery, coral_image,
            "A vivid coral reef welcoming new members to the community.", 0);
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&hero, &gallery);
    if (st == DC_OK) {
        st = dc_string_printf(&title, "# Welcome to %s\n"
                              "Your starting point for the community.",
                              server_name);
    }
    if (st == DC_OK) st = showcase_add_text_child(&hero, dc_string_cstr(&title));
    if (st == DC_OK) st = showcase_add_separator_child(&hero, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &hero,
            "Start with the guide, read the rules, and meet the people keeping "
            "the server welcoming. Each section opens privately, so this page "
            "always stays clean for the next member.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &hero);

    if (st == DC_OK) st = dc_component_v2_container_init(&info);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&info, 0x5865F2u);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &info,
            "## Server info\nEverything important, organized into short pages.");
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Guide", "c2:welcome:guide:1");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_DANGER,
                                       "Rules", "c2:welcome:rules:1");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Staff", "c2:welcome:staff:1");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&info, &row);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &info);

    if (st == DC_OK) st = dc_component_v2_container_init(&partnerships);
    if (st == DC_OK) {
        st = dc_component_v2_set_accent_color(&partnerships, 0xA970FFu);
    }
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &section,
            "## Partnerships\n"
            "**Requirements**\n"
            "• An established, active community\n"
            "• A safe environment with clear moderation\n"
            "• A partnership that benefits both communities");
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &accessory, DC_BUTTON_STYLE_SUCCESS, "Contact us",
            "c2:welcome:contact");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&partnerships, &section);
    if (st == DC_OK) {
        st = dc_message_payload_add_component_move(payload, &partnerships);
    }

    if (st == DC_OK && snapshot->counts_valid) {
        st = dc_string_printf(
            &counts,
            "**%" PRId32 " members**  •  **%" PRId32 " active now**\n"
            "-# A fresh Discord snapshot, cached to avoid unnecessary API traffic.",
            snapshot->member_count, snapshot->presence_count);
    } else if (st == DC_OK) {
        st = dc_string_set_cstr(
            &counts,
            "**Community count is warming up**\n"
            "-# It appears after the first successful guild refresh.");
    }
    if (st == DC_OK && snapshot->last_refresh_ms > 0u) {
        dc_string_t timestamp = {0};
        st = dc_string_init(&timestamp);
        if (st == DC_OK) {
            st = dc_format_timestamp_ms((int64_t)snapshot->last_refresh_ms,
                                        'R', &timestamp);
        }
        if (st == DC_OK) {
            st = dc_string_printf(&refreshed, "-# Counts updated %s • refreshes hourly",
                                  dc_string_cstr(&timestamp));
        }
        dc_string_free(&timestamp);
    } else if (st == DC_OK) {
        st = dc_string_set_cstr(&refreshed,
                                "-# Counts refresh hourly after this page is published.");
    }
    if (st == DC_OK) st = dc_component_v2_container_init(&community);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&community, 0x57F287u);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) {
        st = showcase_add_text_child(&section, "## Our community");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(&section, dc_string_cstr(&counts));
    }
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &accessory, DC_BUTTON_STYLE_SECONDARY, "Refresh",
            "c2:welcome:refresh");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &accessory);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&community, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&community, 1, 1);
    if (st == DC_OK) {
        st = showcase_add_text_child(&community, dc_string_cstr(&refreshed));
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &community);

    dc_string_free(&refreshed);
    dc_string_free(&counts);
    dc_string_free(&title);
    dc_component_free(&community);
    dc_component_free(&accessory);
    dc_component_free(&section);
    dc_component_free(&partnerships);
    dc_component_free(&row);
    dc_component_free(&info);
    dc_component_free(&gallery);
    dc_component_free(&hero);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_welcome_demo(dc_message_payload_t* payload) {
    showcase_welcome_snapshot_t snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    memcpy(snapshot.server_name, "ACI", sizeof("ACI"));
    snapshot.member_count = 1248;
    snapshot.presence_count = 317;
    snapshot.counts_valid = 1;
    snapshot.last_refresh_ms = bot_now_ms();
    return showcase_build_welcome_landing(payload, &snapshot);
}

static dc_status_t showcase_build_welcome_directory(
    dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t row = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st == DC_OK) {
        st = dc_message_payload_add_flags(payload,
                                          (uint64_t)DC_MESSAGE_FLAG_EPHEMERAL);
    }
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0x22B8CFu);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "# Welcome directory\nPick a section. These pages are visible only to you.");
    }
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Guide", "c2:welcome:guide:1");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_DANGER,
                                       "Rules", "c2:welcome:rules:1");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Staff", "c2:welcome:staff:1");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&row);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_welcome_page(dc_message_payload_t* payload,
                                               const char* section_name,
                                               unsigned int page) {
    static const char* const guide_titles[] = {
        "Start here", "Find your way", "Join the community"
    };
    static const char* const guide_bodies[] = {
        "Say hello in the welcome channel, choose the roles that fit you, and "
        "read the announcements before jumping in.",
        "Use the channel descriptions as your map. Keep questions in help, "
        "projects in their topic channels, and casual conversation in chat.",
        "Share your work, welcome new members, and take part at your own pace. "
        "Thoughtful participation matters more than message count."
    };
    static const char* const rules_titles[] = {
        "Respect first", "Keep it safe", "Moderation"
    };
    static const char* const rules_bodies[] = {
        "Treat people with patience. No harassment, hate speech, dog-piling, or "
        "personal attacks—even when a discussion gets heated.",
        "No scams, malicious links, doxxing, spam, or unsafe content. Use content "
        "warnings where appropriate and respect Discord's Terms of Service.",
        "Staff may remove content or restrict access to protect the community. "
        "If a decision feels wrong, appeal privately instead of escalating publicly."
    };
    static const char* const staff_titles[] = {
        "Meet the team", "Ask for help", "Work with us"
    };
    static const char* const staff_bodies[] = {
        "Admins maintain the community, moderators handle safety, and helpers "
        "answer everyday questions. Staff accounts are identified by server roles.",
        "For urgent safety issues, contact a moderator privately. For ordinary "
        "questions, use the help channel so the answer can help everyone.",
        "Partnership and event proposals should include your community, audience, "
        "timeline, and what both sides gain from working together."
    };
    const char* const* titles = NULL;
    const char* const* bodies = NULL;
    const char* label = NULL;
    uint32_t color = 0u;
    char heading[256];
    char previous_id[64];
    char next_id[64];
    dc_component_t container = {0};
    dc_component_t row = {0};
    dc_status_t st = DC_OK;
    int written = 0;
    if (!payload || !section_name) return DC_ERROR_NULL_POINTER;
    if (page < 1u || page > 3u) return DC_ERROR_INVALID_PARAM;
    if (strcmp(section_name, "guide") == 0) {
        titles = guide_titles;
        bodies = guide_bodies;
        label = "Guide";
        color = 0x57F287u;
    } else if (strcmp(section_name, "rules") == 0) {
        titles = rules_titles;
        bodies = rules_bodies;
        label = "Rules";
        color = 0xED4245u;
    } else if (strcmp(section_name, "staff") == 0) {
        titles = staff_titles;
        bodies = staff_bodies;
        label = "Staff";
        color = 0x5865F2u;
    } else {
        return DC_ERROR_INVALID_PARAM;
    }

    written = snprintf(heading, sizeof(heading),
                       "# %s · %u/3\n## %s\n%s",
                       label, page, titles[page - 1u], bodies[page - 1u]);
    if (written < 0 || (size_t)written >= sizeof(heading)) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }
    st = dc_message_payload_init_components_v2(payload);
    if (st == DC_OK) {
        st = dc_message_payload_add_flags(payload,
                                          (uint64_t)DC_MESSAGE_FLAG_EPHEMERAL);
    }
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, color);
    if (st == DC_OK) st = showcase_add_text_child(&container, heading);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 1);
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK && page > 1u) {
        written = snprintf(previous_id, sizeof(previous_id),
                           "c2:welcome:%s:%u", section_name, page - 1u);
        if (written < 0 || (size_t)written >= sizeof(previous_id)) {
            st = DC_ERROR_BUFFER_TOO_SMALL;
        } else {
            st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                           "Previous", previous_id);
        }
    }
    if (st == DC_OK && page < 3u) {
        written = snprintf(next_id, sizeof(next_id),
                           "c2:welcome:%s:%u", section_name, page + 1u);
        if (written < 0 || (size_t)written >= sizeof(next_id)) {
            st = DC_ERROR_BUFFER_TOO_SMALL;
        } else {
            st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                           "Next", next_id);
        }
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "All sections", "c2:welcome:directory");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "-# This private view leaves the public welcome page unchanged.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&row);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_workflow_step(dc_message_payload_t* payload,
                                                unsigned int step) {
    static const uint32_t colors[] = {0x5865F2u, 0xFEE75Cu, 0x57F287u, 0x57F287u};
    static const char* const titles[] = {
        "## Step 1 of 3 — Start",
        "## Step 2 of 3 — Review",
        "## Step 3 of 3 — Confirm",
        "## Workflow complete"
    };
    static const char* const bodies[] = {
        "This state machine uses only custom IDs and typed callback message updates.",
        "The source message was replaced in place with a newly validated payload.",
        "Confirm to finish, or go back without storing server-side session state.",
        "The interaction was acknowledged and the Components V2 message reached its final state."
    };
    dc_component_t container = {0};
    dc_component_t section = {0};
    dc_component_t help = {0};
    dc_component_t row = {0};
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    if (step > 3u) return DC_ERROR_INVALID_PARAM;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Stateful message updates\nA complete interaction flow with no raw response JSON.");
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, colors[step]);
    if (st == DC_OK) st = dc_component_v2_section_init(&section);
    if (st == DC_OK) st = showcase_add_text_child(&section, titles[step]);
    if (st == DC_OK) st = showcase_add_text_child(&section, bodies[step]);
    if (st == DC_OK) {
        st = dc_component_v2_button_init(
            &help, DC_BUTTON_STYLE_SECONDARY, "How?", "c2:flow:help");
    }
    if (st == DC_OK) st = dc_component_v2_set_accessory_move(&section, &help);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &section);
    if (st == DC_OK) st = showcase_add_separator_child(&container, 1, 2);
    if (st == DC_OK) st = dc_component_v2_action_row_init(&row);
    if (st == DC_OK && step == 0u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Start", "c2:flow:review");
    }
    if (st == DC_OK && step == 1u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Back", "c2:flow:start");
    }
    if (st == DC_OK && step == 1u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_PRIMARY,
                                       "Continue", "c2:flow:confirm");
    }
    if (st == DC_OK && step == 2u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Back", "c2:flow:review");
    }
    if (st == DC_OK && step == 2u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Confirm", "c2:flow:complete");
    }
    if (st == DC_OK && step == 3u) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SUCCESS,
                                       "Run again", "c2:flow:start");
    }
    if (st == DC_OK) {
        st = showcase_add_button_child(&row, DC_BUTTON_STYLE_SECONDARY,
                                       "Home", "c2:nav:home");
    }
    if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    dc_component_free(&row);
    dc_component_free(&help);
    dc_component_free(&section);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_build_workflow(dc_message_payload_t* payload) {
    return showcase_build_workflow_step(payload, 0u);
}

static dc_status_t showcase_build_limits(dc_message_payload_t* payload) {
    dc_component_t container = {0};
    dc_component_t row = {0};
    dc_status_t st = DC_OK;
    unsigned int button_number = 0u;
    if (!payload) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_init_components_v2(payload);
    if (st != DC_OK) return st;
    st = showcase_add_text_top(
        payload,
        "# Forty-component stress test\nExactly Discord's global Components V2 limit.");
    if (st == DC_OK) st = dc_component_v2_container_init(&container);
    if (st == DC_OK) st = dc_component_v2_set_accent_color(&container, 0xED4245u);
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "Five full Action Rows, 25 unique buttons, five separators, and four text/layout components.");
    }
    for (unsigned int row_index = 0u; st == DC_OK && row_index < 5u; row_index++) {
        st = dc_component_v2_action_row_init(&row);
        for (unsigned int column = 0u; st == DC_OK && column < 5u; column++) {
            char label[32];
            char custom_id[32];
            dc_button_style_t style = (dc_button_style_t)((column % 4u) + 1u);
            int written = 0;
            button_number++;
            if (button_number == 1u) {
                written = snprintf(label, sizeof(label), "Home");
                if (written >= 0 && (size_t)written < sizeof(label)) {
                    written = snprintf(custom_id, sizeof(custom_id), "c2:nav:home");
                }
            } else {
                written = snprintf(label, sizeof(label), "Button %02u", button_number);
                if (written >= 0 && (size_t)written < sizeof(label)) {
                    written = snprintf(custom_id, sizeof(custom_id),
                                       "c2:limit:%02u", button_number);
                }
            }
            if (written < 0 || (size_t)written >= sizeof(custom_id)) {
                st = DC_ERROR_INVALID_STATE;
                break;
            }
            st = showcase_add_button_child(&row, style, label, custom_id);
        }
        if (st == DC_OK) st = dc_component_v2_add_child_move(&container, &row);
        if (st == DC_OK) st = showcase_add_separator_child(&container, row_index < 4u, 1);
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "All 25 interactive custom IDs are unique and validated before serialization.");
    }
    if (st == DC_OK) {
        st = showcase_add_text_child(
            &container,
            "**Count:** 1 heading + 1 container + 3 text + 5 rows + 25 buttons + 5 separators = **40**.");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &container);
    if (st == DC_OK) st = dc_message_payload_validate(payload);
    dc_component_free(&row);
    dc_component_free(&container);
    if (st != DC_OK) dc_message_payload_free(payload);
    return st;
}

static dc_status_t showcase_send_panel(dc_client_t* client,
                                       dc_snowflake_t channel_id,
                                       showcase_payload_builder_t builder) {
    dc_message_payload_t payload;
    dc_status_t st = DC_OK;
    if (!client || !builder) return DC_ERROR_NULL_POINTER;
    st = builder(&payload);
    if (st != DC_OK) return st;
    st = dc_client_create_message_payload(client, channel_id, &payload, NULL);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t showcase_welcome_fetch_counts(bot_ctx_t* ctx,
                                                 int32_t* members,
                                                 int32_t* presences) {
    dc_guild_t guild = {0};
    dc_status_t st = DC_OK;
    if (!ctx || !members || !presences) return DC_ERROR_NULL_POINTER;
    if (!ctx->client || !dc_snowflake_is_valid(ctx->guild_id)) {
        return DC_ERROR_INVALID_STATE;
    }
    st = dc_client_get_guild_with_counts(ctx->client, ctx->guild_id, &guild);
    if (st == DC_OK && !guild.approximate_member_count.is_set) {
        st = DC_ERROR_NOT_FOUND;
    }
    if (st == DC_OK) {
        *members = guild.approximate_member_count.value;
        *presences = guild.approximate_presence_count.is_set
                         ? guild.approximate_presence_count.value
                         : 0;
        if (*members < 0) *members = 0;
        if (*presences < 0) *presences = 0;
    }
    dc_guild_free(&guild);
    return st;
}

static void showcase_welcome_store_counts(bot_ctx_t* ctx,
                                          int32_t members,
                                          int32_t presences,
                                          uint64_t refreshed_ms) {
    if (!ctx) return;
    if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
    ctx->welcome_member_count = members;
    ctx->welcome_presence_count = presences;
    ctx->welcome_last_refresh_ms = refreshed_ms;
    ctx->welcome_counts_valid = 1;
    if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);
}

static dc_status_t showcase_welcome_render(bot_ctx_t* ctx,
                                           dc_message_payload_t* payload) {
    showcase_welcome_snapshot_t snapshot;
    if (!ctx || !payload) return DC_ERROR_NULL_POINTER;
    showcase_welcome_snapshot(ctx, &snapshot);
    return showcase_build_welcome_landing(payload, &snapshot);
}

static dc_status_t cmd_welcome(dc_client_t* client,
                               const dc_message_t* message,
                               const char* args,
                               void* user_data) {
    bot_ctx_t* ctx = (bot_ctx_t*)user_data;
    dc_message_payload_t payload;
    dc_snowflake_t channel_id = 0u;
    dc_snowflake_t message_id = 0u;
    int32_t members = 0;
    int32_t presences = 0;
    void* image_data = NULL;
    size_t image_size = 0u;
    int refresh_due = 0;
    uint64_t now = 0u;
    dc_status_t count_st = DC_OK;
    dc_status_t st = DC_OK;
    (void)args;
    if (!client || !message || !ctx) return DC_ERROR_NULL_POINTER;

    if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
    channel_id = dc_snowflake_is_valid(ctx->welcome_channel_id)
                     ? ctx->welcome_channel_id
                     : message->channel_id;
    message_id = ctx->welcome_message_id;
    now = bot_now_ms();
    refresh_due = !ctx->welcome_counts_valid ||
                  now >= ctx->welcome_next_refresh_ms;
    if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);

    if (refresh_due) {
        count_st = showcase_welcome_fetch_counts(ctx, &members, &presences);
        if (count_st == DC_OK) {
            showcase_welcome_store_counts(ctx, members, presences, now);
        } else {
            fprintf(stderr, "[showcase] welcome counts: %s\n",
                    dc_status_string(count_st));
        }
        if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
        ctx->welcome_next_refresh_ms = now + ctx->welcome_refresh_interval_ms;
        if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);
    }
    st = showcase_read_welcome_image(&image_data, &image_size);
    if (st != DC_OK) {
        (void)showcase_send_error(client, message->channel_id,
                                  "load welcome image", st);
        return st;
    }
    st = showcase_welcome_render(ctx, &payload);
    if (st == DC_OK) {
        st = dc_message_payload_add_upload(
            &payload, 0u, SHOWCASE_WELCOME_UPLOAD_NAME,
            "ACI welcome image featuring the community's fish mascot.");
    }
    if (st != DC_OK) {
        free(image_data);
        dc_message_payload_free(&payload);
        return st;
    }
    if (dc_snowflake_is_valid(message_id)) {
        st = dc_client_edit_message_payload_multipart(
            client, channel_id, message_id, &payload, image_data, image_size,
            SHOWCASE_WELCOME_UPLOAD_NAME, "image/jpeg", NULL);
    } else {
        st = dc_client_create_message_payload_multipart(
            client, channel_id, &payload, image_data, image_size,
            SHOWCASE_WELCOME_UPLOAD_NAME, "image/jpeg", &message_id);
    }
    free(image_data);
    dc_message_payload_free(&payload);
    if (st == DC_OK) {
        if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
        ctx->welcome_channel_id = channel_id;
        ctx->welcome_message_id = message_id;
        if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);
        fprintf(stdout,
                "[showcase] welcome hub channel=%" PRIu64
                " message=%" PRIu64 "\n",
                (uint64_t)channel_id, (uint64_t)message_id);
    }
    return st;
}

static void* showcase_welcome_refresh_worker(void* user_data) {
    bot_ctx_t* ctx = (bot_ctx_t*)user_data;
    dc_message_payload_t payload;
    dc_snowflake_t channel_id = 0u;
    dc_snowflake_t message_id = 0u;
    int32_t members = 0;
    int32_t presences = 0;
    dc_status_t st = DC_OK;
    if (!ctx) return NULL;

    st = showcase_welcome_fetch_counts(ctx, &members, &presences);
    if (st == DC_OK) {
        showcase_welcome_store_counts(ctx, members, presences, bot_now_ms());
        if (ctx->async_inited) pthread_mutex_lock(&ctx->task_lock);
        channel_id = ctx->welcome_channel_id;
        message_id = ctx->welcome_message_id;
        if (ctx->async_inited) pthread_mutex_unlock(&ctx->task_lock);
        st = showcase_welcome_render(ctx, &payload);
        if (st == DC_OK) {
            st = dc_client_edit_message_payload(ctx->client, channel_id, message_id,
                                                &payload, NULL);
            dc_message_payload_free(&payload);
        }
    }
    if (st != DC_OK) {
        fprintf(stderr, "[showcase] welcome refresh: %s\n",
                dc_status_string(st));
    }
    if (ctx->async_inited) {
        pthread_mutex_lock(&ctx->task_lock);
        ctx->welcome_refresh_inflight = 0;
        ctx->welcome_next_refresh_ms =
            bot_now_ms() + ctx->welcome_refresh_interval_ms;
        if (ctx->tasks_inflight > 0u) ctx->tasks_inflight--;
        pthread_cond_signal(&ctx->task_cv);
        pthread_mutex_unlock(&ctx->task_lock);
    }
    return NULL;
}

static void showcase_welcome_schedule_refresh(bot_ctx_t* ctx) {
    pthread_t thread;
    uint64_t now = bot_now_ms();
    if (!ctx || !ctx->async_inited || !ctx->client) return;
    pthread_mutex_lock(&ctx->task_lock);
    if (ctx->shutting_down || ctx->ready_ms == 0u ||
        ctx->welcome_refresh_inflight ||
        !dc_snowflake_is_valid(ctx->welcome_channel_id) ||
        !dc_snowflake_is_valid(ctx->welcome_message_id) ||
        now < ctx->welcome_next_refresh_ms) {
        pthread_mutex_unlock(&ctx->task_lock);
        return;
    }
    ctx->welcome_refresh_inflight = 1;
    ctx->welcome_next_refresh_ms = now + ctx->welcome_refresh_interval_ms;
    ctx->tasks_inflight++;
    pthread_mutex_unlock(&ctx->task_lock);
    if (pthread_create(&thread, NULL, showcase_welcome_refresh_worker, ctx) == 0) {
        (void)pthread_detach(thread);
        return;
    }
    pthread_mutex_lock(&ctx->task_lock);
    ctx->welcome_refresh_inflight = 0;
    if (ctx->tasks_inflight > 0u) ctx->tasks_inflight--;
    pthread_cond_signal(&ctx->task_cv);
    pthread_mutex_unlock(&ctx->task_lock);
}

static dc_status_t cmd_help(dc_client_t* client, const dc_message_t* message,
                            const char* args, void* user_data) {
    (void)args;
    (void)user_data;
    return showcase_send_panel(client, message->channel_id, showcase_build_panel);
}

#define SHOWCASE_COMPONENT_COMMAND(function_name, builder_name)                         \
    static dc_status_t function_name(dc_client_t* client, const dc_message_t* message, \
                                     const char* args, void* user_data) {              \
        (void)args;                                                                    \
        (void)user_data;                                                               \
        return showcase_send_panel(client, message->channel_id, builder_name);         \
    }

SHOWCASE_COMPONENT_COMMAND(cmd_c2layout, showcase_build_layout)
SHOWCASE_COMPONENT_COMMAND(cmd_c2controls, showcase_build_controls)
SHOWCASE_COMPONENT_COMMAND(cmd_c2gallery, showcase_build_gallery)
SHOWCASE_COMPONENT_COMMAND(cmd_c2theme, showcase_build_theme)
SHOWCASE_COMPONENT_COMMAND(cmd_c2flow, showcase_build_workflow)
SHOWCASE_COMPONENT_COMMAND(cmd_c2limits, showcase_build_limits)
SHOWCASE_COMPONENT_COMMAND(cmd_c2bt, showcase_build_beautiful)
SHOWCASE_COMPONENT_COMMAND(cmd_c2ui, showcase_build_visual)
SHOWCASE_COMPONENT_COMMAND(cmd_device, showcase_build_device)

static dc_status_t cmd_api(dc_client_t* client, const dc_message_t* message,
                           const char* args, void* user_data) {
    (void)args;
    (void)user_data;
    return showcase_send_text(
        client, message->channel_id,
        "## Commands\n"
        "**Components V2:** !components !c2layout !c2controls !c2gallery "
        "!c2theme !c2flow !c2limits !c2bt !c2ui !welcome\n"
        "**Messages:** !raw !serialize !history !message\n"
        "**Typed models:** !me !guild !channel !channels !roles !members\n"
        "**Gateway/core:** !gateway !status !device !time !presence <status>\n"
        "**Actions:** !typing !react\n\n"
        "The client also exposes moderation, threads, invites, webhooks, "
        "AutoMod, application commands, emojis, stickers, scheduled events, "
        "soundboard, multipart, and raw JSON routes. Destructive calls are "
        "deliberately not executed by this showcase.");
}

static dc_status_t cmd_ping(dc_client_t* client, const dc_message_t* message,
                            const char* args, void* user_data) {
    uint64_t created_ms = 0;
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_snowflake_unix_timestamp_ms(message->id, &created_ms);
    if (st == DC_OK) {
        uint64_t now_ms = bot_now_ms();
        uint64_t latency_ms = now_ms >= created_ms ? now_ms - created_ms : 0u;
        st = dc_string_printf(&text, "## Pong\nApproximate latency: **%" PRIu64 " ms**",
                              latency_ms);
    }
    if (st == DC_OK) st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_status(dc_client_t* client, const dc_message_t* message,
                              const char* args, void* user_data) {
    const bot_ctx_t* ctx = (const bot_ctx_t*)user_data;
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    if (!ctx) return DC_ERROR_NULL_POINTER;
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_string_printf(
        &text,
        "## Runtime\nUptime: **%" PRIu64 " seconds**\nGuild ID: **%s**\n"
        "Application ID: **%s**\nPrefix: **%s**",
        (bot_now_ms() - ctx->start_ms) / 1000u,
        dc_snowflake_is_valid(ctx->guild_id) ? "configured" : "missing",
        dc_snowflake_is_valid(ctx->application_id) ? "configured" : "missing",
        BOT_PREFIX);
    if (st == DC_OK) st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_me(dc_client_t* client, const dc_message_t* message,
                          const char* args, void* user_data) {
    dc_user_t user = {0};
    dc_string_t avatar = {0};
    dc_string_t text = {0};
    unsigned int avatar_size = 256u;
    char id[32];
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&avatar);
    if (st != DC_OK) return st;
    st = dc_string_init(&text);
    if (st == DC_OK) st = dc_client_get_current_user(client, &user);
    if (st == DC_OK) st = dc_snowflake_to_cstr(user.id, id, sizeof(id));
    if (st == DC_OK) {
        st = dc_user_get_avatar_url(&user, avatar_size, "png", &avatar);
        if (st != DC_OK) st = dc_user_get_default_avatar_url(&user, avatar_size, &avatar);
    }
    if (st == DC_OK) {
        st = dc_string_printf(&text, "## Current bot user\n**%s**\nID: %s\nAvatar: %s",
                              dc_user_get_display_name(&user), id,
                              dc_string_cstr(&avatar));
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "get current user", st);
    }
    dc_user_free(&user);
    dc_string_free(&text);
    dc_string_free(&avatar);
    return st;
}

static dc_status_t cmd_guild(dc_client_t* client, const dc_message_t* message,
                             const char* args, void* user_data) {
    const bot_ctx_t* ctx = (const bot_ctx_t*)user_data;
    dc_guild_t guild = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    if (!ctx || !dc_snowflake_is_valid(ctx->guild_id)) {
        return showcase_send_text(client, message->channel_id,
                                  "DISCORD_GUILD_ID is not configured.");
    }
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_get_guild(client, ctx->guild_id, &guild);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Guild model\n**%s**\nLocale: %s\nFeatures: %zu\nRoles: %zu",
            dc_string_cstr(&guild.name), dc_string_cstr(&guild.preferred_locale),
            dc_vec_length(&guild.features), dc_vec_length(&guild.roles.items));
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "get guild", st);
    }
    dc_guild_free(&guild);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_channel(dc_client_t* client, const dc_message_t* message,
                               const char* args, void* user_data) {
    dc_channel_t channel = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_get_channel(client, message->channel_id, &channel);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Channel model\nName: **%s**\nType: %d\nTopic: %s\nSlowmode: %d s",
            dc_string_cstr(&channel.name), (int)channel.type,
            dc_string_is_empty(&channel.topic) ? "(none)" : dc_string_cstr(&channel.topic),
            channel.rate_limit_per_user);
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "get channel", st);
    }
    dc_channel_free(&channel);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_channels(dc_client_t* client, const dc_message_t* message,
                                const char* args, void* user_data) {
    const bot_ctx_t* ctx = (const bot_ctx_t*)user_data;
    dc_channel_list_t list = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    if (!ctx || !dc_snowflake_is_valid(ctx->guild_id)) {
        return showcase_send_text(client, message->channel_id,
                                  "DISCORD_GUILD_ID is not configured.");
    }
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_get_guild_channels(client, ctx->guild_id, &list);
    if (st == DC_OK) {
        st = dc_string_printf(&text, "## Typed channels (%zu)\n",
                              dc_vec_length(&list.items));
    }
    size_t shown = dc_vec_length(&list.items);
    if (shown > 12u) shown = 12u;
    for (size_t i = 0; st == DC_OK && i < shown; i++) {
        const dc_channel_t* item = dc_vec_at(&list.items, i);
        if (!item) {
            st = DC_ERROR_INVALID_STATE;
        } else {
            st = dc_string_append_printf(&text, "- [%d] %s\n", (int)item->type,
                                         dc_string_is_empty(&item->name)
                                             ? "(unnamed)"
                                             : dc_string_cstr(&item->name));
        }
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "list channels", st);
    }
    dc_channel_list_free(&list);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_roles(dc_client_t* client, const dc_message_t* message,
                             const char* args, void* user_data) {
    const bot_ctx_t* ctx = (const bot_ctx_t*)user_data;
    dc_role_list_t list = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    if (!ctx || !dc_snowflake_is_valid(ctx->guild_id)) {
        return showcase_send_text(client, message->channel_id,
                                  "DISCORD_GUILD_ID is not configured.");
    }
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_get_guild_roles(client, ctx->guild_id, &list);
    if (st == DC_OK) {
        st = dc_string_printf(&text, "## Typed roles (%zu)\n", dc_vec_length(&list.items));
    }
    size_t shown = dc_vec_length(&list.items);
    if (shown > 12u) shown = 12u;
    for (size_t i = 0; st == DC_OK && i < shown; i++) {
        const dc_role_t* item = dc_vec_at(&list.items, i);
        if (!item) {
            st = DC_ERROR_INVALID_STATE;
        } else {
            st = dc_string_append_printf(&text, "- %s — permissions %" PRIu64 "\n",
                                         dc_string_cstr(&item->name), item->permissions);
        }
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "list roles", st);
    }
    dc_role_list_free(&list);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_members(dc_client_t* client, const dc_message_t* message,
                               const char* args, void* user_data) {
    const bot_ctx_t* ctx = (const bot_ctx_t*)user_data;
    dc_guild_member_list_t list = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    if (!ctx || !dc_snowflake_is_valid(ctx->guild_id)) {
        return showcase_send_text(client, message->channel_id,
                                  "DISCORD_GUILD_ID is not configured.");
    }
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_list_guild_members(client, ctx->guild_id, (uint32_t)10,
                                      (dc_snowflake_t)0, &list);
    if (st == DC_OK) {
        st = dc_string_printf(&text, "## Typed members (%zu)\n", dc_vec_length(&list.items));
    }
    for (size_t i = 0; st == DC_OK && i < dc_vec_length(&list.items); i++) {
        const dc_guild_member_t* item = dc_vec_at(&list.items, i);
        if (!item) {
            st = DC_ERROR_INVALID_STATE;
        } else {
            const char* name = item->has_user
                                   ? dc_user_get_display_name(&item->user)
                                   : "unknown";
            st = dc_string_append_printf(&text, "- %s — %zu roles\n", name,
                                         dc_vec_length(&item->roles));
        }
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "list members", st);
    }
    dc_guild_member_list_free(&list);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_gateway(dc_client_t* client, const dc_message_t* message,
                               const char* args, void* user_data) {
    dc_gateway_info_t info;
    dc_string_t text = {0};
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_gateway_info_init(&info);
    if (st != DC_OK) return st;
    st = dc_string_init(&text);
    if (st == DC_OK) st = dc_client_get_gateway_info(client, &info);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Gateway Bot\nURL: %s\nShards: %u\nSession starts: %u/%u\nConcurrency: %u",
            dc_string_cstr(&info.url), info.shards,
            info.session_limit_remaining, info.session_limit_total,
            info.session_limit_max_concurrency);
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "gateway info", st);
    }
    dc_string_free(&text);
    dc_gateway_info_free(&info);
    return st;
}

static dc_status_t cmd_history(dc_client_t* client, const dc_message_t* message,
                               const char* args, void* user_data) {
    dc_string_t json = {0};
    dc_string_t text = {0};
    dc_json_doc_t doc = {0};
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&json);
    if (st != DC_OK) return st;
    st = dc_string_init(&text);
    if (st == DC_OK) {
        st = dc_client_list_channel_messages_json(
            client, message->channel_id, (uint32_t)5,
            (dc_snowflake_t)0, (dc_snowflake_t)0, (dc_snowflake_t)0, &json);
    }
    if (st == DC_OK) st = dc_json_parse(dc_string_cstr(&json), &doc);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Raw route + JSON parser\nMessages: %zu\nResponse bytes: %zu",
            yyjson_arr_size(doc.root), dc_string_length(&json));
        dc_json_doc_free(&doc);
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "message history", st);
    }
    dc_string_free(&text);
    dc_string_free(&json);
    return st;
}

static dc_status_t cmd_message(dc_client_t* client, const dc_message_t* message,
                               const char* args, void* user_data) {
    dc_message_t fetched = {0};
    dc_string_t text;
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&text);
    if (st != DC_OK) return st;
    st = dc_client_get_message(client, message->channel_id, message->id, &fetched);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Typed message\nContent bytes: %zu\nAttachments: %zu\n"
            "Embeds: %zu\nComponents: %zu\nReactions: %zu",
            dc_string_length(&fetched.content), dc_vec_length(&fetched.attachments),
            dc_vec_length(&fetched.embeds), dc_vec_length(&fetched.components),
            dc_vec_length(&fetched.reactions));
    }
    if (st == DC_OK) {
        st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    } else {
        (void)showcase_send_error(client, message->channel_id, "get message", st);
    }
    dc_message_free(&fetched);
    dc_string_free(&text);
    return st;
}

static dc_status_t cmd_raw(dc_client_t* client, const dc_message_t* message,
                           const char* args, void* user_data) {
    (void)args;
    (void)user_data;
    return dc_client_create_message_json(
        client, message->channel_id,
        "{\"content\":\"Raw JSON escape hatch remains available.\","
        "\"allowed_mentions\":{\"parse\":[]},\"flags\":4096}",
        NULL);
}

static dc_status_t cmd_serialize(dc_client_t* client, const dc_message_t* message,
                                 const char* args, void* user_data) {
    dc_message_payload_t payload;
    dc_component_t display = {0};
    dc_string_t json = {0};
    dc_string_t text = {0};
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_message_payload_init_components_v2(&payload);
    if (st != DC_OK) return st;
    st = dc_string_init(&json);
    if (st == DC_OK) st = dc_string_init(&text);
    if (st == DC_OK) {
        st = dc_component_v2_text_display_init(&display, "Serialized typed component");
    }
    if (st == DC_OK) st = dc_message_payload_add_component_move(&payload, &display);
    if (st == DC_OK) st = dc_message_payload_to_json(&payload, &json);
    if (st == DC_OK) {
        st = dc_string_printf(&text, "## Typed serializer\nJSON: %s", dc_string_cstr(&json));
    }
    if (st == DC_OK) st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    dc_component_free(&display);
    dc_string_free(&text);
    dc_string_free(&json);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t cmd_typing(dc_client_t* client, const dc_message_t* message,
                              const char* args, void* user_data) {
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_client_trigger_typing_indicator(client, message->channel_id);
    if (st != DC_OK) return showcase_send_error(client, message->channel_id, "typing", st);
    return showcase_send_text(client, message->channel_id, "Typing route completed.");
}

static dc_status_t cmd_react(dc_client_t* client, const dc_message_t* message,
                             const char* args, void* user_data) {
    (void)args;
    (void)user_data;
    return dc_client_create_reaction_encoded(
        client, message->channel_id, message->id, "%F0%9F%90%9F");
}

static dc_status_t cmd_presence(dc_client_t* client, const dc_message_t* message,
                                const char* args, void* user_data) {
    const char* status = bot_skip_ws(args);
    dc_status_t st = DC_OK;
    (void)user_data;
    if (strcmp(status, "online") != 0 && strcmp(status, "idle") != 0 &&
        strcmp(status, "dnd") != 0 && strcmp(status, "invisible") != 0) {
        return showcase_send_text(
            client, message->channel_id,
            "Usage: !presence online|idle|dnd|invisible");
    }
    st = dc_client_update_presence(client, status, "FishyDsLib showcase", 0);
    if (st != DC_OK) return showcase_send_error(client, message->channel_id, "presence", st);
    return showcase_send_text(client, message->channel_id,
                              "Presence queued through Gateway opcode 3.");
}

static dc_status_t cmd_time(dc_client_t* client, const dc_message_t* message,
                            const char* args, void* user_data) {
    uint64_t timestamp_ms = 0;
    uint8_t worker = 0;
    uint8_t process = 0;
    uint16_t increment = 0;
    dc_string_t mention = {0};
    dc_string_t text = {0};
    dc_status_t st = DC_OK;
    (void)args;
    (void)user_data;
    st = dc_string_init(&mention);
    if (st != DC_OK) return st;
    st = dc_string_init(&text);
    if (st == DC_OK) st = dc_snowflake_unix_timestamp_ms(message->id, &timestamp_ms);
    if (st == DC_OK) st = dc_snowflake_worker_id(message->id, &worker);
    if (st == DC_OK) st = dc_snowflake_process_id(message->id, &process);
    if (st == DC_OK) st = dc_snowflake_increment(message->id, &increment);
    if (st == DC_OK) st = dc_format_timestamp_ms((int64_t)timestamp_ms, 'F', &mention);
    if (st == DC_OK) {
        st = dc_string_printf(
            &text,
            "## Snowflake utilities\nCreated: %s\nUnix ms: %" PRIu64
            "\nWorker/process/increment: %u/%u/%u",
            dc_string_cstr(&mention), timestamp_ms, (unsigned)worker,
            (unsigned)process, (unsigned)increment);
    }
    if (st == DC_OK) st = showcase_send_text(client, message->channel_id, dc_string_cstr(&text));
    dc_string_free(&text);
    dc_string_free(&mention);
    return st;
}

static const dc_command_t g_commands[] = {
    {"help", "Interactive help", cmd_help},
    {"components", "Components V2 panel", cmd_help},
    {"c2layout", "Sections and containers", cmd_c2layout},
    {"c2controls", "Buttons and select menus", cmd_c2controls},
    {"c2gallery", "Maximum media gallery", cmd_c2gallery},
    {"c2theme", "Accent and spoiler themes", cmd_c2theme},
    {"c2flow", "Typed update workflow", cmd_c2flow},
    {"c2limits", "40-component stress test", cmd_c2limits},
    {"c2bt", "Flagship Components V2 interface", cmd_c2bt},
    {"c2ui", "Visual-first Components V2 experience", cmd_c2ui},
    {"welcome", "Publish or update the persistent welcome hub", cmd_welcome},
    {"api", "API surface overview", cmd_api},
    {"ping", "Gateway latency", cmd_ping},
    {"status", "Runtime status", cmd_status},
    {"device", "Host CPU, memory, storage, and OS", cmd_device},
    {"me", "Current bot user", cmd_me},
    {"guild", "Typed guild", cmd_guild},
    {"channel", "Typed channel", cmd_channel},
    {"channels", "Typed channel list", cmd_channels},
    {"roles", "Typed role list", cmd_roles},
    {"members", "Typed member list", cmd_members},
    {"gateway", "Gateway Bot info", cmd_gateway},
    {"history", "Raw JSON route", cmd_history},
    {"message", "Typed message", cmd_message},
    {"raw", "Raw JSON send", cmd_raw},
    {"serialize", "Typed serializer", cmd_serialize},
    {"typing", "Typing route", cmd_typing},
    {"react", "Reaction route", cmd_react},
    {"presence", "Gateway presence", cmd_presence},
    {"time", "Snowflake formatting", cmd_time}
};

static dc_status_t showcase_interaction_reply(dc_client_t* client,
                                              const dc_interaction_t* interaction,
                                              const char* text) {
    dc_message_payload_t payload;
    dc_component_t display = {0};
    dc_status_t st = dc_message_payload_init_components_v2(&payload);
    if (st != DC_OK) return st;
    st = dc_message_payload_add_flags(&payload, (uint64_t)DC_MESSAGE_FLAG_EPHEMERAL);
    if (st == DC_OK) st = dc_component_v2_text_display_init(&display, text);
    if (st == DC_OK) st = dc_message_payload_add_component_move(&payload, &display);
    if (st == DC_OK) {
        st = dc_client_interaction_respond_message_payload(
            client, interaction->id, dc_string_cstr(&interaction->token), &payload);
    }
    dc_component_free(&display);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t showcase_interaction_update(
    dc_client_t* client,
    const dc_interaction_t* interaction,
    showcase_payload_builder_t builder) {
    dc_message_payload_t payload;
    dc_status_t st = DC_OK;
    if (!client || !interaction || !builder) return DC_ERROR_NULL_POINTER;
    st = builder(&payload);
    if (st != DC_OK) return st;
    st = dc_client_interaction_update_message_payload(
        client, interaction->id, dc_string_cstr(&interaction->token), &payload);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t showcase_interaction_update_workflow(
    dc_client_t* client,
    const dc_interaction_t* interaction,
    unsigned int step) {
    dc_message_payload_t payload;
    dc_status_t st = DC_OK;
    if (!client || !interaction) return DC_ERROR_NULL_POINTER;
    st = showcase_build_workflow_step(&payload, step);
    if (st != DC_OK) return st;
    st = dc_client_interaction_update_message_payload(
        client, interaction->id, dc_string_cstr(&interaction->token), &payload);
    dc_message_payload_free(&payload);
    return st;
}

static dc_status_t showcase_interaction_private_payload(
    dc_client_t* client,
    const dc_interaction_t* interaction,
    dc_message_payload_t* payload) {
    dc_status_t st = DC_OK;
    int update_existing = 0;
    if (!client || !interaction || !payload) return DC_ERROR_NULL_POINTER;
    update_existing = interaction->has_message &&
                      (interaction->message.flags &
                       (uint64_t)DC_MESSAGE_FLAG_EPHEMERAL) != 0u;
    if (update_existing) {
        st = dc_client_interaction_update_message_payload(
            client, interaction->id, dc_string_cstr(&interaction->token), payload);
    } else {
        st = dc_client_interaction_respond_message_payload(
            client, interaction->id, dc_string_cstr(&interaction->token), payload);
    }
    return st;
}

static int showcase_parse_welcome_page(const char* custom_id,
                                       char* section,
                                       size_t section_size,
                                       unsigned int* page) {
    static const char prefix[] = "c2:welcome:";
    const char* value = NULL;
    const char* colon = NULL;
    char* end = NULL;
    unsigned long parsed = 0u;
    size_t name_length = 0u;
    if (!custom_id || !section || !page || section_size == 0u) return 0;
    if (strncmp(custom_id, prefix, sizeof(prefix) - 1u) != 0) return 0;
    value = custom_id + sizeof(prefix) - 1u;
    colon = strchr(value, ':');
    if (!colon) return 0;
    name_length = (size_t)(colon - value);
    if (name_length == 0u || name_length >= section_size) return 0;
    errno = 0;
    parsed = strtoul(colon + 1, &end, 10);
    if (errno != 0 || end == colon + 1 || *end != '\0' ||
        parsed < 1u || parsed > 3u) {
        return 0;
    }
    memcpy(section, value, name_length);
    section[name_length] = '\0';
    if (strcmp(section, "guide") != 0 && strcmp(section, "rules") != 0 &&
        strcmp(section, "staff") != 0) {
        return 0;
    }
    *page = (unsigned int)parsed;
    return 1;
}

static dc_status_t showcase_interaction_welcome_page(
    dc_client_t* client,
    const dc_interaction_t* interaction,
    const char* section,
    unsigned int page) {
    dc_message_payload_t payload;
    dc_status_t st = showcase_build_welcome_page(&payload, section, page);
    if (st == DC_OK) {
        st = showcase_interaction_private_payload(client, interaction, &payload);
        dc_message_payload_free(&payload);
    }
    return st;
}

static dc_status_t showcase_interaction_welcome_directory(
    dc_client_t* client,
    const dc_interaction_t* interaction) {
    dc_message_payload_t payload;
    dc_status_t st = showcase_build_welcome_directory(&payload);
    if (st == DC_OK) {
        st = showcase_interaction_private_payload(client, interaction, &payload);
        dc_message_payload_free(&payload);
    }
    return st;
}

static showcase_payload_builder_t showcase_navigation_builder(const char* custom_id) {
    if (!custom_id) return NULL;
    if (strcmp(custom_id, "c2:nav:home") == 0 ||
        strcmp(custom_id, "showcase:refresh") == 0) {
        return showcase_build_panel;
    }
    if (strcmp(custom_id, "c2:nav:layout") == 0) return showcase_build_layout;
    if (strcmp(custom_id, "c2:nav:controls") == 0) return showcase_build_controls;
    if (strcmp(custom_id, "c2:nav:gallery") == 0) return showcase_build_gallery;
    if (strcmp(custom_id, "c2:nav:theme") == 0) return showcase_build_theme;
    if (strcmp(custom_id, "c2:nav:flow") == 0) return showcase_build_workflow;
    if (strcmp(custom_id, "c2:nav:limits") == 0) return showcase_build_limits;
    if (strcmp(custom_id, "c2:nav:beautiful") == 0) return showcase_build_beautiful;
    if (strcmp(custom_id, "c2:nav:visual") == 0) return showcase_build_visual;
    if (strcmp(custom_id, "c2:device:refresh") == 0) return showcase_build_device;
    return NULL;
}

static dc_status_t showcase_interaction_reply_selection(
    dc_client_t* client,
    const dc_interaction_t* interaction) {
    dc_string_t response = {0};
    dc_status_t st = DC_OK;
    if (!client || !interaction) return DC_ERROR_NULL_POINTER;
    st = dc_string_init(&response);
    if (st == DC_OK) {
        st = dc_string_printf(
            &response,
            "## Typed selection callback\n**Control:** `%s`\n**Values:** `%s`\n"
            "**Resolved entities:** %s",
            dc_string_cstr(&interaction->data.custom_id),
            interaction->data.has_values
                ? dc_string_cstr(&interaction->data.values_json)
                : "[]",
            interaction->data.has_resolved ? "preserved as JSON" : "not included");
    }
    if (st == DC_OK) {
        st = showcase_interaction_reply(client, interaction,
                                        dc_string_cstr(&response));
    }
    dc_string_free(&response);
    return st;
}

static dc_status_t showcase_interaction_reply_button(
    dc_client_t* client,
    const dc_interaction_t* interaction) {
    dc_string_t response = {0};
    dc_status_t st = DC_OK;
    if (!client || !interaction) return DC_ERROR_NULL_POINTER;
    st = dc_string_init(&response);
    if (st == DC_OK) {
        st = dc_string_printf(
            &response,
            "## Button acknowledged\n`%s`\nComponent ID: **%d**\n"
            "This ephemeral reply was built from a typed message payload.",
            dc_string_cstr(&interaction->data.custom_id),
            interaction->data.component_id.is_set
                ? interaction->data.component_id.value
                : 0);
    }
    if (st == DC_OK) {
        st = showcase_interaction_reply(client, interaction,
                                        dc_string_cstr(&response));
    }
    dc_string_free(&response);
    return st;
}

static const char* showcase_beautiful_button_response(const char* custom_id) {
    if (!custom_id) return NULL;
    if (strcmp(custom_id, "c2:bt:overview") == 0) {
        return "## Workspace overview\n"
               "**7** component views • **4** workflow states • **40** validated components\n"
               "-# The dashboard keeps primary context visible and reveals detail on demand.";
    }
    if (strcmp(custom_id, "c2:bt:activity") == 0) {
        return "## Recent activity\n"
               "`now` Payload validated\n"
               "`now` Interaction acknowledged\n"
               "`now` Ephemeral detail rendered\n"
               "-# No public-channel noise was created by this action.";
    }
    if (strcmp(custom_id, "c2:bt:tools") == 0) {
        return "## Quick tools\n"
               "Use `!serialize` to inspect generated JSON, `!status` for runtime state, "
               "and `!c2flow` for a complete update workflow.";
    }
    if (strcmp(custom_id, "c2:bt:preferences") == 0) {
        return "## Preferences\n"
               "High-level payloads are mention-safe by default. Raw JSON remains an "
               "explicit opt-in escape hatch, never a hidden implementation detail.";
    }
    if (strcmp(custom_id, "c2:bt:gateway-health") == 0) {
        return "## Gateway health\n"
               "**State:** connected\n**Heartbeat:** managed\n**Resume:** supported\n"
               "-# Live numeric telemetry belongs in an application state model; this page demonstrates the UI pattern.";
    }
    if (strcmp(custom_id, "c2:bt:rest-health") == 0) {
        return "## REST health\n"
               "Requests use typed routes over the shared transport, while Discord bucket "
               "headers and error bodies remain available to lower-level callers.";
    }
    if (strcmp(custom_id, "c2:ui:itinerary") == 0) {
        return "## Moonlit Reef itinerary\n"
               "**19:30**  Meet your guide at the south pier\n"
               "**20:00**  Enter the water after the safety briefing\n"
               "**20:45**  Cross the lantern reef\n"
               "**21:30**  Return for warm drinks and photographs\n"
               "-# Equipment and guide are included. This is a UI demonstration only.";
    }
    return NULL;
}

static void showcase_handle_interaction(bot_ctx_t* ctx, const char* event_data) {
    dc_interaction_t interaction = {0};
    dc_status_t st = dc_gateway_event_parse_interaction_create(event_data, &interaction);
    if (st != DC_OK) {
        fprintf(stderr, "[showcase] interaction parse: %s\n", dc_status_string(st));
        return;
    }
    if (interaction.type == DC_INTERACTION_TYPE_APPLICATION_COMMAND &&
        interaction.has_data && interaction.data.has_name &&
        strcmp(dc_string_cstr(&interaction.data.name), "fishy") == 0) {
        dc_message_payload_t payload;
        st = showcase_build_panel(&payload);
        if (st == DC_OK) {
            st = dc_client_interaction_respond_message_payload(
                ctx->client, interaction.id, dc_string_cstr(&interaction.token), &payload);
            dc_message_payload_free(&payload);
        }
    } else if (interaction.type == DC_INTERACTION_TYPE_MESSAGE_COMPONENT &&
               interaction.has_data && interaction.data.has_custom_id) {
        const char* custom_id = dc_string_cstr(&interaction.data.custom_id);
        char welcome_section[16];
        unsigned int welcome_page = 0u;
        showcase_payload_builder_t builder = showcase_navigation_builder(custom_id);
        if (showcase_parse_welcome_page(custom_id, welcome_section,
                                        sizeof(welcome_section), &welcome_page)) {
            st = showcase_interaction_welcome_page(
                ctx->client, &interaction, welcome_section, welcome_page);
        } else if (strcmp(custom_id, "c2:welcome:directory") == 0) {
            st = showcase_interaction_welcome_directory(ctx->client, &interaction);
        } else if (strcmp(custom_id, "c2:welcome:contact") == 0) {
            st = showcase_interaction_reply(
                ctx->client, &interaction,
                "## Contact the ACI team\n"
                "Send the staff a short private message with your community, "
                "audience, proposal, and preferred timeline.\n"
                "-# Replace this copy with your ticket channel, form, or contact policy.");
        } else if (strcmp(custom_id, "c2:welcome:refresh") == 0) {
            if (interaction.has_message &&
                dc_snowflake_is_valid(interaction.message.channel_id) &&
                dc_snowflake_is_valid(interaction.message.id)) {
                int refresh_due = 0;
                uint64_t now = bot_now_ms();
                pthread_mutex_lock(&ctx->task_lock);
                ctx->welcome_channel_id = interaction.message.channel_id;
                ctx->welcome_message_id = interaction.message.id;
                refresh_due = !ctx->welcome_refresh_inflight &&
                              now >= ctx->welcome_next_refresh_ms;
                if (refresh_due) ctx->welcome_next_refresh_ms = 0u;
                pthread_mutex_unlock(&ctx->task_lock);
                if (refresh_due) {
                    st = dc_client_interaction_defer_update(
                        ctx->client, interaction.id,
                        dc_string_cstr(&interaction.token));
                } else {
                    st = showcase_interaction_reply(
                        ctx->client, &interaction,
                        "## Community snapshot\n"
                        "The displayed count is still fresh. It updates automatically "
                        "on the configured hourly-or-longer schedule.\n"
                        "-# The cache prevents a public button from spamming Discord's API.");
                }
            } else {
                st = showcase_interaction_reply(
                    ctx->client, &interaction,
                    "The welcome message could not be identified for refresh.");
            }
        } else if (builder) {
            st = showcase_interaction_update(ctx->client, &interaction, builder);
        } else if (strcmp(custom_id, "c2:bt:refresh") == 0) {
            st = showcase_interaction_update(
                ctx->client, &interaction, showcase_build_beautiful);
        } else if (strcmp(custom_id, "c2:bt:customize") == 0) {
            st = dc_client_interaction_show_modal_json(
                ctx->client, interaction.id, dc_string_cstr(&interaction.token),
                "{\"custom_id\":\"c2:bt:customize-submit\","
                "\"title\":\"Customize your control center\",\"components\":[{"
                "\"type\":18,\"label\":\"What should the dashboard prioritize?\","
                "\"description\":\"Tell us what belongs above the fold.\",\"component\":{"
                "\"type\":4,\"custom_id\":\"priority\",\"style\":2,"
                "\"required\":true,\"min_length\":3,\"max_length\":300,"
                "\"placeholder\":\"Gateway health, moderation, analytics...\"}}]}");
        } else if (strcmp(custom_id, "c2:ui:reserve") == 0) {
            st = dc_client_interaction_show_modal_json(
                ctx->client, interaction.id, dc_string_cstr(&interaction.token),
                "{\"custom_id\":\"c2:ui:reserve-submit\","
                "\"title\":\"Reserve Moonlit Reef\",\"components\":[{"
                "\"type\":18,\"label\":\"Experience level\","
                "\"description\":\"Help the guide choose the right pace.\",\"component\":{"
                "\"type\":4,\"custom_id\":\"experience\",\"style\":1,"
                "\"required\":true,\"min_length\":2,\"max_length\":60,"
                "\"placeholder\":\"Open Water · 12 dives\"}},{"
                "\"type\":18,\"label\":\"Anything we should know?\","
                "\"description\":\"Optional accessibility, equipment, or dietary notes.\","
                "\"component\":{\"type\":4,\"custom_id\":\"notes\",\"style\":2,"
                "\"required\":false,\"max_length\":300,"
                "\"placeholder\":\"Optional notes\"}}]}");
        } else if (strcmp(custom_id, "c2:flow:start") == 0) {
            st = showcase_interaction_update_workflow(ctx->client, &interaction, 0u);
        } else if (strcmp(custom_id, "c2:flow:review") == 0) {
            st = showcase_interaction_update_workflow(ctx->client, &interaction, 1u);
        } else if (strcmp(custom_id, "c2:flow:confirm") == 0) {
            st = showcase_interaction_update_workflow(ctx->client, &interaction, 2u);
        } else if (strcmp(custom_id, "c2:flow:complete") == 0) {
            st = showcase_interaction_update_workflow(ctx->client, &interaction, 3u);
        } else if (strcmp(custom_id, "c2:flow:help") == 0) {
            st = showcase_interaction_reply(
                ctx->client, &interaction,
                "## How this works\nEach button selects a complete typed payload. "
                "Callback type 7 replaces the source message after validation.");
        } else if (strcmp(custom_id, "showcase:modal") == 0) {
            st = dc_client_interaction_show_modal_json(
                ctx->client, interaction.id, dc_string_cstr(&interaction.token),
                "{\"custom_id\":\"showcase:modal-submit\","
                "\"title\":\"FishyDsLib raw modal\",\"components\":[{"
                "\"type\":18,\"label\":\"Notes\","
                "\"description\":\"Raw JSON escape hatch\",\"component\":{"
                "\"type\":4,\"custom_id\":\"notes\",\"style\":2,"
                "\"required\":false,\"placeholder\":\"Type anything\"}}]}");
        } else if (strncmp(custom_id, "c2:select:", (size_t)10) == 0 ||
                   strcmp(custom_id, "showcase:select") == 0) {
            st = showcase_interaction_reply_selection(ctx->client, &interaction);
        } else {
            const char* response = showcase_beautiful_button_response(custom_id);
            if (response) {
                st = showcase_interaction_reply(ctx->client, &interaction, response);
            } else {
                st = showcase_interaction_reply_button(ctx->client, &interaction);
            }
        }
    } else if (interaction.type == DC_INTERACTION_TYPE_MODAL_SUBMIT) {
        if (interaction.has_data && interaction.data.has_custom_id &&
            strcmp(dc_string_cstr(&interaction.data.custom_id),
                   "c2:bt:customize-submit") == 0) {
            st = showcase_interaction_reply(
                ctx->client, &interaction,
                "## Preference captured\nYour modal submission was parsed and preserved. "
                "A real application can now persist it and rebuild this typed dashboard per user.");
        } else if (interaction.has_data && interaction.data.has_custom_id &&
                   strcmp(dc_string_cstr(&interaction.data.custom_id),
                          "c2:ui:reserve-submit") == 0) {
            st = showcase_interaction_reply(
                ctx->client, &interaction,
                "## Request received\n"
                "**Moonlit Reef · Saturday at 20:00**\n"
                "Your preferences were captured safely. No real reservation or payment was made.\n"
                "-# This completes the visual example's button → modal → confirmation journey.");
        } else {
            st = showcase_interaction_reply(
                ctx->client, &interaction,
                "Modal submission parsed into dc_interaction_t.");
        }
    }
    if (st != DC_OK) {
        fprintf(stderr, "[showcase] interaction response: %s\n", dc_status_string(st));
    }
    dc_interaction_free(&interaction);
}

static void showcase_on_event(const char* event_name,
                              const char* event_data,
                              void* user_data) {
    bot_ctx_t* ctx = (bot_ctx_t*)user_data;
    if (!ctx || !event_name || !event_data) return;
    if (strcmp(event_name, "READY") == 0) {
        dc_gateway_ready_t ready;
        dc_status_t st = dc_gateway_ready_init(&ready);
        if (st == DC_OK) st = dc_gateway_event_parse_ready(event_data, &ready);
        if (st == DC_OK) {
            ctx->ready_ms = bot_now_ms();
            if (!dc_snowflake_is_valid(ctx->application_id) &&
                ready.application_id.is_set) {
                ctx->application_id = ready.application_id.value;
            }
            fprintf(stdout, "[showcase] READY as %s in %zu guild(s)\n",
                    dc_user_get_display_name(&ready.user),
                    dc_vec_length(&ready.guilds));
        }
        dc_gateway_ready_free(&ready);
    } else if (strcmp(event_name, "INTERACTION_CREATE") == 0) {
        showcase_handle_interaction(ctx, event_data);
    } else if (strcmp(event_name, "MESSAGE_CREATE") == 0) {
        bot_dispatch_async(ctx, event_name, event_data);
    }
}

static void showcase_on_state(dc_gateway_state_t state, void* user_data) {
    bot_ctx_t* ctx = (bot_ctx_t*)user_data;
    if (ctx) ctx->last_state_ms = bot_now_ms();
    fprintf(stdout, "[showcase] gateway state %d\n", (int)state);
}

static size_t showcase_component_tree_count(const dc_component_t* component) {
    size_t count = 0u;
    if (!component) return 0u;
    count = 1u;
    for (size_t i = 0; i < dc_vec_length(&component->components); i++) {
        const dc_component_t* child = dc_vec_at(&component->components, i);
        count += showcase_component_tree_count(child);
    }
    count += showcase_component_tree_count(component->accessory);
    return count;
}

static size_t showcase_payload_component_count(const dc_message_payload_t* payload) {
    size_t count = 0u;
    if (!payload) return 0u;
    for (size_t i = 0; i < dc_vec_length(&payload->components); i++) {
        const dc_component_t* component = dc_vec_at(&payload->components, i);
        count += showcase_component_tree_count(component);
    }
    return count;
}

static dc_status_t showcase_self_test(void) {
    static const struct {
        const char* name;
        showcase_payload_builder_t builder;
    } cases[] = {
        {"home", showcase_build_panel},
        {"layout", showcase_build_layout},
        {"controls", showcase_build_controls},
        {"gallery", showcase_build_gallery},
        {"themes", showcase_build_theme},
        {"workflow", showcase_build_workflow},
        {"limits", showcase_build_limits},
        {"beautiful", showcase_build_beautiful},
        {"visual", showcase_build_visual},
        {"device", showcase_build_device},
        {"welcome", showcase_build_welcome_demo},
        {"welcome-directory", showcase_build_welcome_directory}
    };
    dc_status_t st = DC_OK;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        dc_message_payload_t payload;
        dc_string_t json = {0};
        st = cases[i].builder(&payload);
        if (st == DC_OK) st = dc_string_init(&json);
        if (st == DC_OK) st = dc_message_payload_validate(&payload);
        if (st == DC_OK &&
            (cases[i].builder == showcase_build_limits ||
             cases[i].builder == showcase_build_beautiful) &&
            showcase_payload_component_count(&payload) != DC_COMPONENTS_V2_MAX_TOTAL) {
            st = DC_ERROR_INVALID_STATE;
        }
        if (st == DC_OK && cases[i].builder == showcase_build_visual &&
            showcase_payload_component_count(&payload) !=
                SHOWCASE_VISUAL_COMPONENT_COUNT) {
            st = DC_ERROR_INVALID_STATE;
        }
        if (st == DC_OK) st = dc_message_payload_to_json(&payload, &json);
        if (st != DC_OK) {
            fprintf(stderr, "[showcase:self-test] %s: %s\n",
                    cases[i].name, dc_status_string(st));
        }
        dc_string_free(&json);
        dc_message_payload_free(&payload);
        if (st != DC_OK) return st;
    }
    for (unsigned int step = 1u; step <= 3u; step++) {
        dc_message_payload_t payload;
        dc_string_t json = {0};
        st = showcase_build_workflow_step(&payload, step);
        if (st == DC_OK) st = dc_string_init(&json);
        if (st == DC_OK) st = dc_message_payload_to_json(&payload, &json);
        dc_string_free(&json);
        dc_message_payload_free(&payload);
        if (st != DC_OK) {
            fprintf(stderr, "[showcase:self-test] workflow step %u: %s\n",
                    step, dc_status_string(st));
            return st;
        }
    }
    {
        static const char* const sections[] = {"guide", "rules", "staff"};
        for (size_t section = 0u;
             section < sizeof(sections) / sizeof(sections[0]); section++) {
            for (unsigned int page = 1u; page <= 3u; page++) {
                dc_message_payload_t payload;
                dc_string_t json = {0};
                st = showcase_build_welcome_page(&payload, sections[section], page);
                if (st == DC_OK) st = dc_string_init(&json);
                if (st == DC_OK) st = dc_message_payload_to_json(&payload, &json);
                dc_string_free(&json);
                dc_message_payload_free(&payload);
                if (st != DC_OK) {
                    fprintf(stderr,
                            "[showcase:self-test] welcome %s page %u: %s\n",
                            sections[section], page, dc_status_string(st));
                    return st;
                }
            }
        }
    }
    fprintf(stdout, "[showcase:self-test] all Components V2 payloads valid\n");
    return DC_OK;
}

int main(int argc, char** argv) {
    bot_ctx_t ctx;
    dc_string_t token;
    dc_string_t gateway_url;
    dc_client_config_t config;
    dc_user_agent_t user_agent;
    char log_level_value[32];
    dc_status_t st = DC_OK;
    int router_inited = 0;
    int async_inited = 0;
    int exit_code = 1;
    memset(&ctx, 0, sizeof(ctx));
    memset(log_level_value, 0, sizeof(log_level_value));
    memcpy(ctx.welcome_server_name, "ACI", sizeof("ACI"));
    ctx.welcome_refresh_interval_ms = 60u * 60u * 1000u;

    if (argc == 2 && argv && strcmp(argv[1], "--self-test") == 0) {
        return showcase_self_test() == DC_OK ? 0 : 1;
    }

    signal(SIGINT, showcase_on_signal);
    signal(SIGTERM, showcase_on_signal);
    st = dc_string_init(&token);
    if (st != DC_OK) return 1;
    st = dc_string_init(&gateway_url);
    if (st != DC_OK) {
        dc_string_free(&token);
        return 1;
    }
    st = bot_load_token(__FILE__, &token);
    if (st != DC_OK) goto cleanup;
    if (bot_load_gateway_url(__FILE__, &gateway_url) != DC_OK) {
        (void)dc_string_clear(&gateway_url);
    }
    (void)bot_load_guild_id(__FILE__, &ctx.guild_id);
    (void)showcase_load_id("DISCORD_CLIENT_ID", &ctx.application_id);
    (void)showcase_load_id("DISCORD_WELCOME_CHANNEL_ID",
                           &ctx.welcome_channel_id);
    (void)showcase_load_id("DISCORD_WELCOME_MESSAGE_ID",
                           &ctx.welcome_message_id);
    (void)showcase_load_text("WELCOME_SERVER_NAME", ctx.welcome_server_name,
                             sizeof(ctx.welcome_server_name));
    (void)showcase_load_text("LOG_LEVEL", log_level_value,
                             sizeof(log_level_value));
    {
        uint64_t refresh_minutes = 0u;
        if (showcase_load_u64("WELCOME_UPDATE_MINUTES", &refresh_minutes) == DC_OK) {
            if (refresh_minutes < 60u) {
                fprintf(stderr,
                        "[config] WELCOME_UPDATE_MINUTES must be at least 60; "
                        "using 60\n");
                refresh_minutes = 60u;
            }
            if (refresh_minutes <= UINT64_MAX / (60u * 1000u)) {
                ctx.welcome_refresh_interval_ms = refresh_minutes * 60u * 1000u;
            }
        }
    }
    if (dc_snowflake_is_valid(ctx.welcome_message_id) &&
        !dc_snowflake_is_valid(ctx.welcome_channel_id)) {
        fprintf(stderr,
                "[config] DISCORD_WELCOME_MESSAGE_ID requires "
                "DISCORD_WELCOME_CHANNEL_ID; ignoring the message ID\n");
        ctx.welcome_message_id = 0u;
    }

    st = dc_command_router_init(&ctx.router, BOT_PREFIX);
    if (st != DC_OK) goto cleanup;
    router_inited = 1;
    ctx.router.user_data = &ctx;
    st = dc_command_router_add_many(
        &ctx.router, g_commands, sizeof(g_commands) / sizeof(g_commands[0]));
    if (st != DC_OK) goto cleanup;
    if (!bot_ctx_init_async(&ctx)) {
        st = DC_ERROR_INVALID_STATE;
        goto cleanup;
    }
    async_inited = 1;

    dc_client_config_init(&config);
    user_agent = bot_user_agent();
    config.token = dc_string_cstr(&token);
    config.intents = DC_INTENT_GUILDS | DC_INTENT_GUILD_MEMBERS |
                     DC_INTENT_GUILD_MESSAGES | DC_INTENT_GUILD_MESSAGE_REACTIONS |
                     DC_INTENT_MESSAGE_CONTENT;
    config.event_callback = showcase_on_event;
    config.state_callback = showcase_on_state;
    config.user_data = &ctx;
    config.log_callback = dc_log_default_callback;
    config.log_level = bot_parse_log_level(log_level_value);
    fprintf(stdout, "[config] LOG_LEVEL=%s\n",
            dc_log_level_string(config.log_level));
    st = dc_client_config_set_user_agent_info(&config, &user_agent);
    if (st != DC_OK) goto cleanup;
    st = dc_client_create(&config, &ctx.client);
    if (st != DC_OK) goto cleanup;
    ctx.start_ms = bot_now_ms();

    if (dc_snowflake_is_valid(ctx.application_id)) {
        dc_status_t command_st = dc_client_create_command_simple(
            ctx.client, ctx.application_id, ctx.guild_id,
            "fishy", "Open the FishyDsLib showcase",
            "demo", "Optional showcase section", 0);
        if (command_st == DC_OK) ctx.slash_registered = 1;
        if (command_st != DC_OK) {
            fprintf(stderr, "[showcase] slash registration: %s\n",
                    dc_status_string(command_st));
        }
    }

    if (dc_string_is_empty(&gateway_url)) {
        st = dc_client_start(ctx.client);
    } else {
        st = dc_client_start_with_gateway_url(ctx.client,
                                              dc_string_cstr(&gateway_url));
    }
    if (st != DC_OK) goto cleanup;
    fprintf(stdout,
            "[showcase] running; use %shelp, %swelcome, or /fishy\n",
            BOT_PREFIX, BOT_PREFIX);
    while (g_running) {
        st = dc_client_process(ctx.client, BOT_PROCESS_MS);
        if (st != DC_OK && st != DC_ERROR_TIMEOUT) break;
        showcase_welcome_schedule_refresh(&ctx);
    }
    if (st == DC_OK || st == DC_ERROR_TIMEOUT) exit_code = 0;

cleanup:
    if (async_inited) bot_ctx_shutdown_async(&ctx);
    if (ctx.client) (void)dc_client_stop(ctx.client);
    dc_client_free(ctx.client);
    if (router_inited) dc_command_router_free(&ctx.router);
    if (st != DC_OK && st != DC_ERROR_TIMEOUT) {
        fprintf(stderr, "[showcase] exit: %s\n", dc_status_string(st));
    }
    dc_env_secure_clear_string(&token);
    dc_string_free(&gateway_url);
    dc_string_free(&token);
    return exit_code;
}
