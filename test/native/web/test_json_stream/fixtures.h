#pragma once

// Real replies of the KC868-A8 (0.5.3 git 439f2667, 10.20.30.48, 2026-10-19, the operator's 43-object project) as
// fixtures of test_json_stream: each is parsed, written whole with serializeJson() and in the sections of its handler
// with json_stream::Composer, and the two byte strings must be equal (Z-743).  Pretty-printed to keep lines short;
// the whitespace is dropped by the parser.

namespace fixtures
{

// GET /api/status.
inline constexpr const char *kStatus = R"json(
{
 "device": {
  "hostname": "panel",
  "version": "0.5.3",
  "build_time": "2026-10-19 14:25 +0200",
  "git": "439f2667",
  "uptime_s": 343,
  "reset_reason": "restart: user",
  "safe_mode": {
   "active": false,
   "level": "normal",
   "disabled": [],
   "web": "full",
   "net": "normal",
   "settings": "stored",
   "culprit_task": "",
   "culprit": "",
   "crash_streak": 0,
   "sw_restart_streak": 0,
   "crash_by": {
    "clu": 0,
    "plugins": 0,
    "ui": 0,
    "web": 0,
    "net": 0,
    "boot": 0,
    "unknown": 0
   },
   "restarts_refused": 0,
   "restart_refused_reason": ""
  },
  "ota_pending": false,
  "config_from_nvs": true,
  "config_unreadable": false
 },
 "net": {
  "uplink": "eth",
  "uplink_up": true,
  "service_mode": false,
  "links": [
   {
    "link": "eth",
    "state": "up",
    "has_ip": true,
    "ip": "10.20.30.48",
    "mac": "20:E7:C8:6C:1F:5F",
    "rssi": 0,
    "speed_mbps": 100,
    "full_duplex": true,
    "clients": 0,
    "fault": "none",
    "link_downs": 0,
    "leases": 1
   }
  ],
  "mode": "connecting",
  "ssid": "",
  "ip": "10.20.30.48",
  "mac": "20:E7:C8:6C:1F:5F",
  "rssi": 0,
  "ap_active": false,
  "ap_clients": 0,
  "connected_for_s": 339,
  "ip_config_error": 0,
  "power_save": false,
  "console_bind": "none",
  "sockets": {
   "used": 5,
   "max": 16,
   "tftp_borrow": false,
   "services": [
    {
     "name": "http",
     "used": 3,
     "max": 5,
     "failures": 0
    },
    {
     "name": "clu_udp",
     "used": 1,
     "max": 1,
     "failures": 0
    },
    {
     "name": "tftp",
     "used": 0,
     "max": 1,
     "failures": 0
    },
    {
     "name": "telnet_log",
     "used": 0,
     "max": 1,
     "failures": 0
    },
    {
     "name": "telnet_shell",
     "used": 0,
     "max": 1,
     "failures": 0
    },
    {
     "name": "mqtt",
     "used": 0,
     "max": 1,
     "failures": 0
    },
    {
     "name": "clu_tcp",
     "used": 1,
     "max": 3,
     "failures": 0
    },
    {
     "name": "modbus_tcp",
     "used": 0,
     "max": 4,
     "failures": 0
    }
   ]
  }
 },
 "time": {
  "synced": true,
  "local": "2026-10-19 16:28:14"
 },
 "power": {
  "state": "active",
  "next_transition_s": null,
  "inhibit": 16,
  "backlight_external": false,
  "wake_cause": "power-on/reset",
  "cpu_mhz": 240
 },
 "memory": {
  "internal_free": 89284,
  "internal_min_free": 42352,
  "internal_largest": 65524,
  "internal_free_limit": 12288,
  "internal_largest_limit": 4096,
  "stack_limit": 512,
  "heap_low": false,
  "stack_low": false,
  "internal_min": 42352,
  "psram_free": 0,
  "psram_total": 0,
  "psram_largest": 0,
  "psram_low": false,
  "psram_low_threshold": 262144
 },
 "hw": {
  "chip_rev": 301,
  "devices": [
   {
    "id": "din",
    "title": "Wejścia DI1–DI8 (PCF8574 0x22)",
    "ok": true
   },
   {
    "id": "rel",
    "title": "Przekaźniki K1–K8 (PCF8574 0x24)",
    "ok": true
   }
  ],
  "i2c": true,
  "i2c_errors": 0
 },
 "display": {
  "state": "none"
 },
 "clu": {
  "identity": "clu",
  "limit_overflow": null,
  "running": true,
  "enabled": true,
  "factory": true,
  "project_key_set": true,
  "tftp": false,
  "files": true,
  "fs_formatted": false,
  "udp": true,
  "tftp_listen": true,
  "tcp_listen": true,
  "tcp_clients": 0,
  "qos_link": false,
  "tcp_dropped": 0,
  "devices": true,
  "devices_file_rejected": false,
  "sensors_dropped": 0,
  "outputs_refresh_skipped": false,
  "object_alloc_failed": false,
  "loop": {
   "window_ms": 10095,
   "passes": 99,
   "passes_per_s": 9.806835067,
   "sleep_avg_ms": 100,
   "sleep_cause": "max",
   "sleep_cause_passes": 99,
   "early_wakes": 1,
   "more_waiting": 0,
   "top_step": "drain",
   "top_step_us": 16265,
   "steps_us": {
    "configs": 2716,
    "devices": 9806,
    "discovery": 2441,
    "set_clu_ip": 996,
    "tftp_socket": 857,
    "drain": 16265,
    "config_json": 485,
    "telnet": 2958,
    "watchdog_log": 3299,
    "port_io": 4239,
    "gate": 298,
    "lua_panel": 14023,
    "client_reports": 1630,
    "persist": 1218,
    "tftp_tick": 952,
    "logs": 2252,
    "publish": 2051,
    "sleep": 10021283
   }
  },
  "workspace": true,
  "lua_loaded": true,
  "lua_emergency": false,
  "lua_emergency_cause": "none",
  "gate_tcp_map_failed": false,
  "events_dropped": 0,
  "events_no_memory": 0,
  "therm_no_scheduler": false,
  "lua_slice_timeouts": 0,
  "lua_host_errors": 0,
  "telnet_level": 0,
  "telnet_listen": false,
  "telnet_client": false,
  "telnet_dropped": 0,
  "telnet_shell_listen": false,
  "telnet_shell_client": false,
  "telnet_shell_credentials": false,
  "clu_log_bytes": 0,
  "lua_heap_used": 0,
  "lua_heap_peak": 0,
  "lua_heap_limit": 0,
  "lua_heap_denied": 0,
  "lua_heap_failed": 0,
  "file_buffer_no_memory": 0,
  "frame_no_memory": 0,
  "remote_too_long": 0,
  "udp_send_failed": 0,
  "client_reports_dropped": 0,
  "storage_save_failed": false,
  "key_store_failed": false,
  "client_reports_cloud": 0,
  "port_input_overflow": 0,
  "pool_full": 0,
  "freedraw_overflow": false,
  "tree_names": 29,
  "tree_name_issues": 0,
  "value_ports_no_data": 0,
  "value_ports": [],
  "sn": 1215045468,
  "phase": "project",
  "ip": "10.20.30.48",
  "ip_mode": "om",
  "om_ip_addr": "10.20.30.48",
  "clu_ip": "10.20.30.48",
  "ip_mismatch": false,
  "om_ip_pending": false,
  "om_req_ip": "",
  "ip_mismatch_reason": 0,
  "lua": "wczytana",
  "lua_req": "",
  "script": {
   "engine": "static",
   "loaded": true,
   "emergency": false,
   "ready": true,
   "load_error": "none",
   "objects": {
    "used": 43,
    "max": 80
   },
   "events": 1,
   "actions": 147,
   "variables": 0,
   "memory": {
    "names": 2408,
    "pool": 3080,
    "objects": 4264,
    "texts": 0
   },
   "anomaly_total": 0,
   "anomalies_dropped": 0,
   "anomalies": [],
   "req": {
    "answered": 21,
    "refused": 0,
    "unanswered": 0,
    "last_refused": "",
    "last_kind": ""
   },
   "clients": 0,
   "events_dropped": 0,
   "action_errors": 0,
   "remote_failed": 0,
   "reports_dropped": 0,
   "text_cut": 0
  },
  "secret_key_set": true
 },
 "board_resources": {
  "rev": 1,
  "conflicts": [],
  "warnings": []
 },
 "board": {
  "id": "kc868-a8",
  "title": "Kincony KC868-A8",
  "variant": "n4",
  "chip": "esp32",
  "env": "kc868a8-n4",
  "flash": {
   "build": 4194304,
   "chip": 4194304
  },
  "psram": {
   "build": 0,
   "found": 0
  },
  "ota": false,
  "fs_bytes": 458752,
  "features": [
   "ethernet",
   "onewire",
   "i2c_expander"
  ],
  "identities": [
   "clu"
  ],
  "net": {
   "uplinks": [
    "eth"
   ],
   "ap_modes": [
    "service"
   ]
  },
  "devices": [
   {
    "id": "din",
    "title": "Wejścia DI1–DI8 (PCF8574 0x22)",
    "state": "ok"
   },
   {
    "id": "rel",
    "title": "Przekaźniki K1–K8 (PCF8574 0x24)",
    "state": "ok"
   }
  ],
  "checks": [],
  "limits": {
   "modules": {
    "max": 2,
    "used": 2
   },
   "sensors": {
    "max": 20,
    "used": 9
   },
   "object_slots": {
    "max": 80,
    "used": 0,
    "peak": 0
   },
   "lua_heap": {
    "max": 0,
    "used": 0,
    "peak": 0
   },
   "coroutines": {
    "max": 0,
    "used": 0,
    "peak": 0
   },
   "mqtt_channels": {
    "max": 4,
    "used": 0
   },
   "modbus_channels": {
    "max": 0,
    "used": 0
   },
   "uart": {
    "max": 0,
    "used": 0
   },
   "onewire": {
    "max": 1,
    "used": 1
   },
   "i2c": {
    "max": 0,
    "used": 0
   },
   "devices_json": {
    "max": 6144,
    "used": 1650
   }
  }
 },
 "cpu": {},
 "tasks": [
  {
   "name": "app",
   "core": 1,
   "stack_free": 1464,
   "stack_low": false
  },
  {
   "name": "net",
   "core": 0,
   "stack_free": 3644,
   "stack_low": false
  },
  {
   "name": "clu",
   "core": 1,
   "stack_free": 14428,
   "stack_low": false
  },
  {
   "name": "log",
   "core": 0,
   "stack_free": 1236,
   "stack_low": false
  },
  {
   "name": "cluplug",
   "core": 0,
   "stack_free": 2968,
   "stack_low": false
  },
  {
   "name": "cluio",
   "core": 0,
   "stack_free": 3304,
   "stack_low": false
  },
  {
   "name": "dinsamp",
   "core": 0,
   "stack_free": 1944,
   "stack_low": false
  },
  {
   "name": "httpd",
   "core": 0,
   "stack_free": 2016,
   "stack_low": false
  }
 ],
 "diag": {
  "reset_reason": "restart: user",
  "crash_streak": 0,
  "safe_mode": false,
  "ota_pending": false,
  "heap_low": false,
  "log_lost": 0,
  "log_uart_dropped": 30,
  "log_idf_raw": 0
 },
 "plugins": {
  "channel_count": 6,
  "channels_enabled": 2,
  "channels_unavailable": 0,
  "lua_ready": true,
  "board_config": "missing",
  "config": "missing",
  "not_started": false,
  "issue_count": 0,
  "level": "ok",
  "adc_errors": 0,
  "sampler": {
   "base_ms": 1,
   "drops": 225,
   "core0_percent": 0
  },
  "binding_issue_count": 0,
  "binding_issues": [],
  "expanders_no_memory": false,
  "expanders": [
   {
    "id": "din",
    "name": "Wejścia DI1–DI8 (PCF8574 0x22",
    "builtin": true,
    "state": "ok"
   },
   {
    "id": "rel",
    "name": "Przekaźniki K1–K8 (PCF8574 0x",
    "builtin": true,
    "state": "ok"
   }
  ],
  "i2c_buses": [],
  "files": []
 },
 "mqtt": {
  "enabled": false,
  "level": "off",
  "settings_valid": false,
  "running": false,
  "connected": false,
  "tls": false,
  "tls_insecure": false,
  "ca_present": false,
  "last_error": "none",
  "rx_per_s": 0,
  "tx_per_s": 0,
  "rx_per_min": 0,
  "tx_per_min": 0,
  "rx_total": 0,
  "tx_total": 0,
  "connects": 0,
  "flapping": false,
  "decode_errors": 0,
  "last_decode_error": "ok",
  "decode_errors_recent": false,
  "publish_failed": 0,
  "publish_failed_recent": false,
  "events_dropped": 0,
  "channels": 0,
  "no_data": 0,
  "binding_issues": 0,
  "mirror_ports": 0,
  "mirror_no_memory": false,
  "temps_sensors": 0,
  "temps_period_s": 0,
  "config": "missing",
  "prefix": "",
  "field_missing": []
 },
 "onewire": {
  "enabled": true,
  "level": "ok",
  "bus": "ok",
  "gpio": 14,
  "sensors": 9,
  "present": 9,
  "lost": 0,
  "bound": 9,
  "unsupported": 0,
  "crc_errors": 0,
  "read_errors": 0,
  "scanning": false,
  "scanned": true,
  "last_scan_age_s": 340,
  "last_scan_found": 9,
  "last_scan_result": "done",
  "too_many": false,
  "binding_issues": 0,
  "duplicate_roms": 0,
  "config": "missing",
  "buses": [
   {
    "id": "ow1",
    "gpio": 14,
    "state": "ok",
    "sensors": 9,
    "present": 9,
    "lost": 0,
    "crc_errors": 0,
    "scanning": false,
    "too_many": false,
    "duplicate_roms": 0
   }
  ],
  "lost_sensors": []
 },
 "rs485": [],
 "web": {
  "json_overflow": 0,
  "paced": 6,
  "status_build_us": 22684,
  "status_cached": 0
 },
 "auth": {
  "enabled": true
 },
 "coredump": {
  "present": true,
  "size": 31876
 }
})json";

// GET /api/memory.
inline constexpr const char *kMemory = R"json(
{
 "internal_free": 90496,
 "internal_min_free": 42352,
 "internal_largest": 65524,
 "internal_free_limit": 12288,
 "internal_largest_limit": 4096,
 "stack_limit": 512,
 "heap_low": false,
 "stack_low": false,
 "sram": {
  "total": 289096,
  "free": 89340,
  "largest": 65524,
  "min_free": 42352,
  "used": 199756,
  "listed": 34688,
  "unattributed": 165068,
  "blocks": [
   {
    "name": "workspace",
    "owner": "clu",
    "bytes": 8304,
    "count": 1,
    "item_bytes": 8304
   },
   {
    "name": "static objects",
    "owner": "clu",
    "bytes": 4264,
    "count": 1,
    "item_bytes": 4264
   },
   {
    "name": "onewire bus state",
    "owner": "onewire",
    "bytes": 3188,
    "count": 1,
    "item_bytes": 3188
   },
   {
    "name": "static pool",
    "owner": "clu",
    "bytes": 3080,
    "count": 1,
    "item_bytes": 3080
   },
   {
    "name": "static names",
    "owner": "clu",
    "bytes": 2408,
    "count": 1,
    "item_bytes": 2408
   },
   {
    "name": "pcf857x instance",
    "owner": "pcf857x",
    "bytes": 2240,
    "count": 2,
    "item_bytes": 1120
   },
   {
    "name": "memory registry",
    "owner": "core",
    "bytes": 2096,
    "count": 1,
    "item_bytes": 2096
   },
   {
    "name": "esp32 plugin state",
    "owner": "esp32_plugin",
    "bytes": 1992,
    "count": 1,
    "item_bytes": 1992
   },
   {
    "name": "log ring",
    "owner": "log",
    "bytes": 1728,
    "count": 8
   },
   {
    "name": "tree name table",
    "owner": "clu",
    "bytes": 1624,
    "count": 1,
    "item_bytes": 1624
   },
   {
    "name": "pcf857x state",
    "owner": "pcf857x",
    "bytes": 1596,
    "count": 1,
    "item_bytes": 1596
   },
   {
    "name": "pcf857x view",
    "owner": "pcf857x",
    "bytes": 1176,
    "count": 1,
    "item_bytes": 1176
   },
   {
    "name": "onewire plugin state",
    "owner": "onewire",
    "bytes": 992,
    "count": 1,
    "item_bytes": 992
   }
  ]
 },
 "psram": {
  "total": 0,
  "free": 0,
  "largest": 0,
  "min_free": 0,
  "used": 0,
  "listed": 0,
  "unattributed": 0,
  "blocks": [],
  "xip": {
   "page_bytes": 65536,
   "text_bytes": 994560,
   "rodata_bytes": 598740,
   "text_in_psram": false,
   "rodata_in_psram": false,
   "text_pages": 0,
   "rodata_pages": 0,
   "bytes": 0,
   "assets_moved_bytes": 0,
   "rodata_pages_saved": 0,
   "rodata_pages_before": 0,
   "saved_bytes": 0
  }
 },
 "flash": {
  "chip_bytes": 4194304,
  "partitions": [
   {
    "label": "nvs",
    "type": "data",
    "subtype": "nvs",
    "offset": 36864,
    "size": 20480
   },
   {
    "label": "factory",
    "type": "app",
    "subtype": "factory",
    "offset": 65536,
    "size": 3604480,
    "running": true,
    "image_bytes": 1697664
   },
   {
    "label": "storage",
    "type": "data",
    "subtype": "spiffs",
    "offset": 3670016,
    "size": 458752,
    "fs_total": 458752,
    "fs_used": 49152
   },
   {
    "label": "coredump",
    "type": "data",
    "subtype": "coredump",
    "offset": 4128768,
    "size": 65536
   }
  ],
  "nvs": {
   "used_entries": 35,
   "free_entries": 595,
   "total_entries": 630,
   "namespaces": 2
  }
 },
 "stacks": [
  {
   "name": "ui",
   "bytes": 9216,
   "running": false,
   "psram": false,
   "min_free": 0,
   "stack_free": 0,
   "stack_low": true
  },
  {
   "name": "net",
   "bytes": 6144,
   "running": true,
   "psram": false,
   "min_free": 3644,
   "stack_free": 3644,
   "stack_low": false
  },
  {
   "name": "clu",
   "bytes": 20480,
   "running": true,
   "psram": false,
   "min_free": 14428,
   "stack_free": 14428,
   "stack_low": false
  },
  {
   "name": "logcon",
   "bytes": 3072,
   "running": true,
   "psram": false,
   "min_free": 1236,
   "stack_free": 1236,
   "stack_low": false
  },
  {
   "name": "cluplug",
   "bytes": 6144,
   "running": true,
   "psram": false,
   "min_free": 2968,
   "stack_free": 2968,
   "stack_low": false
  },
  {
   "name": "cluio",
   "bytes": 6144,
   "running": true,
   "psram": false,
   "min_free": 3304,
   "stack_free": 3304,
   "stack_low": false
  },
  {
   "name": "dinsamp",
   "bytes": 3072,
   "running": true,
   "psram": false,
   "min_free": 1944,
   "stack_free": 1944,
   "stack_low": false
  },
  {
   "name": "httpd",
   "bytes": 6144,
   "running": true,
   "psram": false,
   "min_free": 1888,
   "stack_free": 1888,
   "stack_low": false
  },
  {
   "name": "loopTask",
   "bytes": 4096,
   "running": true,
   "psram": false,
   "min_free": 1464,
   "stack_free": 1464,
   "stack_low": false
  },
  {
   "name": "mqtt_task",
   "bytes": 4096,
   "running": false,
   "psram": false,
   "min_free": 0,
   "stack_free": 0,
   "stack_low": true
  }
 ],
 "objects": {
  "bytes": 0,
  "internal_bytes": 0
 },
 "registry": {
  "ready": true,
  "in_psram": false,
  "tracked": 12,
  "dropped": 12,
  "rows_left_out": 0,
  "missed": 0
 },
 "boot_steps": [
  {
   "name": "log ring",
   "owner": "app",
   "bytes": 1796,
   "free_after": 249272,
   "largest_after": 110580
  },
  {
   "name": "supervisor",
   "owner": "app",
   "bytes": 64,
   "free_after": 249208,
   "largest_after": 110580
  },
  {
   "name": "log console",
   "owner": "app",
   "bytes": 3592,
   "free_after": 245616,
   "largest_after": 110580
  },
  {
   "name": "settings",
   "owner": "app",
   "bytes": 696,
   "free_after": 241932,
   "largest_after": 110580
  },
  {
   "name": "power and board",
   "owner": "app",
   "bytes": 1980,
   "free_after": 239952,
   "largest_after": 110580
  },
  {
   "name": "littlefs",
   "owner": "app",
   "bytes": 1864,
   "free_after": 238088,
   "largest_after": 110580
  },
  {
   "name": "network start",
   "owner": "app",
   "bytes": 22060,
   "free_after": 216028,
   "largest_after": 110580
  },
  {
   "name": "web server",
   "owner": "app",
   "bytes": 30728,
   "free_after": 185220,
   "largest_after": 110580
  },
  {
   "name": "ethernet driver",
   "owner": "net",
   "bytes": 30936,
   "free_after": 182940,
   "largest_after": 110580
  },
  {
   "name": "cluplug task",
   "owner": "cluplug",
   "bytes": 6776,
   "free_after": 176260,
   "largest_after": 110580
  },
  {
   "name": "cluio task",
   "owner": "cluplug",
   "bytes": 6856,
   "free_after": 169372,
   "largest_after": 110580
  },
  {
   "name": "mqtt plugin",
   "owner": "cluio",
   "bytes": 0,
   "free_after": 169340,
   "largest_after": 110580
  },
  {
   "name": "1-wire plugin",
   "owner": "cluio",
   "bytes": 0,
   "free_after": 169340,
   "largest_after": 110580
  },
  {
   "name": "plugin files",
   "owner": "cluplug",
   "bytes": 13452,
   "free_after": 162776,
   "largest_after": 110580
  },
  {
   "name": "esp32 plugin",
   "owner": "cluplug",
   "bytes": 2088,
   "free_after": 160688,
   "largest_after": 110580
  },
  {
   "name": "pcf857x plugin",
   "owner": "cluplug",
   "bytes": 5272,
   "free_after": 155416,
   "largest_after": 110580
  },
  {
   "name": "module logic",
   "owner": "clu",
   "bytes": 2344,
   "free_after": 149140,
   "largest_after": 110580
  },
  {
   "name": "task",
   "owner": "clu",
   "bytes": 21880,
   "free_after": 126680,
   "largest_after": 90100
  },
  {
   "name": "workspace",
   "owner": "clu",
   "bytes": 8708,
   "free_after": 117940,
   "largest_after": 90100
  },
  {
   "name": "file store",
   "owner": "clu",
   "bytes": 248,
   "free_after": 117692,
   "largest_after": 90100
  },
  {
   "name": "module list",
   "owner": "clu",
   "bytes": 6600,
   "free_after": 111092,
   "largest_after": 90100
  },
  {
   "name": "tree names",
   "owner": "clu",
   "bytes": 0,
   "free_after": 111092,
   "largest_after": 90100
  },
  {
   "name": "project",
   "owner": "clu",
   "bytes": 20120,
   "free_after": 85748,
   "largest_after": 73716
  },
  {
   "name": "sockets",
   "owner": "clu",
   "bytes": 824,
   "free_after": 84924,
   "largest_after": 73716
  },
  {
   "name": "mqtt state",
   "owner": "mqtt",
   "bytes": 9892,
   "free_after": 82904,
   "largest_after": 73716
  },
  {
   "name": "mqtt client",
   "owner": "mqtt",
   "bytes": 10256,
   "free_after": 72524,
   "largest_after": 65524
  }
 ],
 "boot_steps_dropped": 0
})json";

// GET /api/clu/devices.
inline constexpr const char *kDevices = R"json(
{
 "schema": 1,
 "panel_sn": 1215045468,
 "types": [
  {
   "name": "IO_MODULE_DIN_8",
   "one_wire": false,
   "hub": false,
   "sn_max": 2147483647,
   "ports": [
    {
     "id": "dout0",
     "kind": "out"
    },
    {
     "id": "dout1",
     "kind": "out"
    },
    {
     "id": "dout2",
     "kind": "out"
    },
    {
     "id": "dout3",
     "kind": "out"
    },
    {
     "id": "dout4",
     "kind": "out"
    },
    {
     "id": "dout5",
     "kind": "out"
    },
    {
     "id": "dout6",
     "kind": "out"
    },
    {
     "id": "dout7",
     "kind": "out"
    },
    {
     "id": "din0",
     "kind": "in"
    },
    {
     "id": "din1",
     "kind": "in"
    },
    {
     "id": "din2",
     "kind": "in"
    },
    {
     "id": "din3",
     "kind": "in"
    },
    {
     "id": "din4",
     "kind": "in"
    },
    {
     "id": "din5",
     "kind": "in"
    },
    {
     "id": "din6",
     "kind": "in"
    },
    {
     "id": "din7",
     "kind": "in"
    },
    {
     "id": "voltage",
     "kind": "value",
     "value": "voltage",
     "unit": "V",
     "min": 0,
     "max": 24
    }
   ]
  },
  {
   "name": "ANALOG_DIN",
   "one_wire": false,
   "hub": true,
   "sn_max": 2147483647,
   "ports": [
    {
     "id": "ain0",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain1",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain2",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain3",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain4",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain5",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "ain6",
     "kind": "value",
     "value": "analog_in",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "aout0",
     "kind": "value_out",
     "value": "analog_out",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "aout1",
     "kind": "value_out",
     "value": "analog_out",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "aout2",
     "kind": "value_out",
     "value": "analog_out",
     "unit": "V",
     "min": 0,
     "max": 10
    },
    {
     "id": "aout3",
     "kind": "value_out",
     "value": "analog_out",
     "unit": "V",
     "min": 0,
     "max": 10
    }
   ]
  },
  {
   "name": "DIGITAL_INPUT_MINI_FM",
   "one_wire": false,
   "hub": true,
   "sn_max": 2147483647,
   "ports": [
    {
     "id": "din0",
     "kind": "in"
    },
    {
     "id": "din1",
     "kind": "in"
    },
    {
     "id": "voltage",
     "kind": "value",
     "value": "voltage",
     "unit": "V",
     "min": 0,
     "max": 24
    }
   ]
  },
  {
   "name": "ONE_WIRE",
   "one_wire": true,
   "hub": false,
   "sn_max": 4294967295,
   "ports": [
    {
     "id": "temp",
     "kind": "value",
     "value": "temperature",
     "unit": "°C",
     "min": -55,
     "max": 125
    }
   ]
  }
 ],
 "fixed": true,
 "locked": true,
 "rev": 1,
 "modules": [
  {
   "type": "IO_MODULE_DIN_8",
   "sn": 1215045469,
   "name": "IO_MODULE_DIN_8",
   "ports": {
    "dout0": "rel/k1",
    "dout1": "rel/k2",
    "dout2": "rel/k3",
    "dout3": "rel/k4",
    "dout4": "rel/k5",
    "dout5": "rel/k6",
    "dout6": "rel/k7",
    "dout7": "rel/k8",
    "din0": "din/di1",
    "din1": "din/di2",
    "din2": "din/di3",
    "din3": "din/di4",
    "din4": "din/di5",
    "din5": "din/di6",
    "din6": "din/di7",
    "din7": "din/di8"
   },
   "names": {
    "dout0": "x1215045469_DOUT_01",
    "dout1": "x1215045469_DOUT_02",
    "dout2": "x1215045469_DOUT_03",
    "dout3": "x1215045469_DOUT_04",
    "dout4": "x1215045469_DOUT_05",
    "dout5": "x1215045469_DOUT_06",
    "dout6": "x1215045469_DOUT_07",
    "dout7": "x1215045469_DOUT_08",
    "din0": "x1215045469_DIN_01",
    "din1": "x1215045469_DIN_02",
    "din2": "x1215045469_DIN_03",
    "din3": "x1215045469_DIN_04",
    "din4": "x1215045469_DIN_05",
    "din5": "x1215045469_DIN_06",
    "din6": "x1215045469_DIN_07",
    "din7": "x1215045469_DIN_08"
   }
  },
  {
   "type": "DIGITAL_INPUT_MINI_FM",
   "sn": 1215045470,
   "name": "DIGITAL_INPUT_MINI_FM",
   "ports": {
    "din0": "esp32/gpio13",
    "din1": "esp32/gpio32"
   },
   "names": {
    "din0": "x1215045470_DIN_01",
    "din1": "x1215045470_DIN_02"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2990262196,
   "name": "1W 28b4c73bb222074a",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28b4c73bb222074a"
   },
   "names": {
    "temp": "x2990262196_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2980487156,
   "name": "1W 28f49fa6b1220913",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28f49fa6b1220913"
   },
   "names": {
    "temp": "x2980487156_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2985748876,
   "name": "1W 288ce9f6b1220903",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/288ce9f6b1220903"
   },
   "names": {
    "temp": "x2985748876_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2984567218,
   "name": "1W 28b2e1e4b12209fc",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28b2e1e4b12209fc"
   },
   "names": {
    "temp": "x2984567218_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 1631074802,
   "name": "1W 28f23938612206a2",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28f23938612206a2"
   },
   "names": {
    "temp": "x1631074802_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2989983894,
   "name": "1W 28968837b2220706",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28968837b2220706"
   },
   "names": {
    "temp": "x2989983894_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2984707998,
   "name": "1W 289e07e7b12209f9",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/289e07e7b12209f9"
   },
   "names": {
    "temp": "x2984707998_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2989697745,
   "name": "1W 28d12a33b2220748",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28d12a33b2220748"
   },
   "names": {
    "temp": "x2989697745_ONEW_SENSOR_01"
   }
  },
  {
   "type": "ONE_WIRE",
   "sn": 2982430175,
   "name": "1W 28df45c4b1220929",
   "hub": 1215045470,
   "ports": {
    "temp": "onewire/28df45c4b1220929"
   },
   "names": {
    "temp": "x2982430175_ONEW_SENSOR_01"
   }
  }
 ]
})json";

// GET /api/plugins/state.
inline constexpr const char *kPluginsState = R"json(
{
 "now_ms": 343012,
 "channels": [
  {
   "id": "gpio13",
   "label": "GPIO13",
   "kind": "din",
   "mode": "din",
   "enabled": true,
   "available": true,
   "value": 1,
   "gpio": 13,
   "connector": "TEM/HUMI 2#"
  },
  {
   "id": "gpio14",
   "label": "GPIO14",
   "kind": "din",
   "mode": "off",
   "enabled": false,
   "available": false,
   "value": 0,
   "gpio": 14,
   "connector": "TEM/HUMI 1#",
   "taken_by": "onewire"
  },
  {
   "id": "gpio32",
   "label": "GPIO32",
   "kind": "din",
   "mode": "din",
   "enabled": true,
   "available": true,
   "value": 1,
   "gpio": 32,
   "connector": "TEM/HUMI 3#"
  },
  {
   "id": "gpio33",
   "label": "GPIO33",
   "kind": "din",
   "mode": "off",
   "enabled": false,
   "available": false,
   "value": 0,
   "gpio": 33,
   "connector": "TEM/HUMI 4#"
  },
  {
   "id": "gpio34",
   "label": "GPIO34",
   "kind": "din",
   "mode": "off",
   "enabled": false,
   "available": false,
   "value": 0,
   "gpio": 34,
   "connector": "A1 0–5 V",
   "range_mv": 5000,
   "ports": [
    {
     "id": "ain0",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain1",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain2",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain3",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain4",
     "range_v": 5,
     "fit": true
    },
    {
     "id": "ain5",
     "range_v": 5,
     "fit": true
    }
   ]
  },
  {
   "id": "gpio35",
   "label": "GPIO35",
   "kind": "din",
   "mode": "off",
   "enabled": false,
   "available": false,
   "value": 0,
   "gpio": 35,
   "connector": "A2 0–5 V",
   "range_mv": 5000,
   "ports": [
    {
     "id": "ain0",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain1",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain2",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain3",
     "range_v": 10,
     "fit": false
    },
    {
     "id": "ain4",
     "range_v": 5,
     "fit": true
    },
    {
     "id": "ain5",
     "range_v": 5,
     "fit": true
    }
   ]
  }
 ],
 "lua_ready": true,
 "binding_issue_count": 0,
 "binding_issues": [],
 "mqtt": {
  "channels": [],
  "binding_issue_count": 0,
  "binding_issues": [],
  "listen": {
   "max_topics": 4,
   "payload_bytes": 64,
   "min_s": 60,
   "max_s": 300,
   "active": false
  }
 },
 "onewire": {
  "buses": [
   {
    "id": "ow1",
    "gpio": 14,
    "state": "ok",
    "sensors": 9,
    "present": 9,
    "lost": 0,
    "crc_errors": 0,
    "scanning": false,
    "too_many": false,
    "duplicate_roms": 0
   }
  ],
  "sensors": [
   {
    "rom": "28b4c73bb222074a",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2990262196,
    "found": true,
    "bound": true,
    "sn": 2990262196,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 29.6,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28f49fa6b1220913",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2980487156,
    "found": true,
    "bound": true,
    "sn": 2980487156,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 24,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "288ce9f6b1220903",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2985748876,
    "found": true,
    "bound": true,
    "sn": 2985748876,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 27.3,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28b2e1e4b12209fc",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2984567218,
    "found": true,
    "bound": true,
    "sn": 2984567218,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 29.6,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28f23938612206a2",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 1631074802,
    "found": true,
    "bound": true,
    "sn": 1631074802,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 28.1,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28968837b2220706",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2989983894,
    "found": true,
    "bound": true,
    "sn": 2989983894,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 29.8,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "289e07e7b12209f9",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2984707998,
    "found": true,
    "bound": true,
    "sn": 2984707998,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 28,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28d12a33b2220748",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2989697745,
    "found": true,
    "bound": true,
    "sn": 2989697745,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 24.4,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   },
   {
    "rom": "28df45c4b1220929",
    "family": "ds18b20",
    "bus": "ow1",
    "gpio": 14,
    "clu_sn": 2982430175,
    "found": true,
    "bound": true,
    "sn": 2982430175,
    "present": true,
    "lost": false,
    "has_value": true,
    "temp": 29.9,
    "bits": 12,
    "age_s": 39,
    "errors": 0,
    "last_error": "ok"
   }
  ],
  "binding_issue_count": 0,
  "binding_issues": []
 },
 "expanders": [
  {
   "id": "din",
   "name": "Wejścia DI1–DI8 (PCF8574 0x22",
   "builtin": true,
   "state": "ok",
   "bus": "board",
   "addr": 34,
   "channels": [
    {
     "id": "di1",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din0"
    },
    {
     "id": "di2",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din1"
    },
    {
     "id": "di3",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din2"
    },
    {
     "id": "di4",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din3"
    },
    {
     "id": "di5",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din4"
    },
    {
     "id": "di6",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din5"
    },
    {
     "id": "di7",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din6"
    },
    {
     "id": "di8",
     "kind": "din",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "din7"
    }
   ]
  },
  {
   "id": "rel",
   "name": "Przekaźniki K1–K8 (PCF8574 0x",
   "builtin": true,
   "state": "ok",
   "bus": "board",
   "addr": 36,
   "channels": [
    {
     "id": "k1",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout0"
    },
    {
     "id": "k2",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout1"
    },
    {
     "id": "k3",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout2"
    },
    {
     "id": "k4",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout3"
    },
    {
     "id": "k5",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout4"
    },
    {
     "id": "k6",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout5"
    },
    {
     "id": "k7",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout6"
    },
    {
     "id": "k8",
     "kind": "dout",
     "invert": true,
     "value": 0,
     "bound": true,
     "sn": 1215045469,
     "port": "dout7"
    }
   ]
  }
 ],
 "rs485": []
})json";

// GET /api/board/pins.
inline constexpr const char *kBoardPins = R"json(
{
 "board": "kc868-a8",
 "config": "missing",
 "rev": 1,
 "pins": [
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 0,
   "role": "button",
   "caps": 0,
   "strapping": true,
   "available": false,
   "reason": "BOOT – tryb serwisowy"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 1,
   "role": "uart0_tx",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "UART0 TXD → CH340 (konsola USB)"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 2,
   "role": "rf433",
   "caps": 0,
   "strapping": true,
   "available": false,
   "reason": "odbiornik/nadajnik 433 MHz"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 3,
   "role": "uart0_rx",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "UART0 RXD ← CH340 (konsola USB)"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 4,
   "role": "i2c_sda",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "I2C SDA płytki (PCF8574 0x22, 0x24, złącze I2C)"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 5,
   "role": "i2c_scl",
   "caps": 0,
   "strapping": true,
   "available": false,
   "reason": "I2C SCL płytki (PCF8574 0x22, 0x24, złącze I2C)"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 12,
   "role": "strap",
   "caps": 0,
   "strapping": true,
   "available": false,
   "reason": "MTDI – napięcie flash"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": {
    "plugin": "esp32",
    "use": "din",
    "label": "gpio13"
   },
   "conflict": [],
   "warning": null,
   "gpio": 13,
   "role": "none",
   "caps": 59,
   "strapping": false,
   "available": true,
   "connector": "TEM/HUMI 2#"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": {
    "plugin": "onewire",
    "use": "onewire",
    "label": "ow1"
   },
   "conflict": [],
   "warning": null,
   "gpio": 14,
   "role": "none",
   "caps": 59,
   "strapping": false,
   "available": true,
   "connector": "TEM/HUMI 1#"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 15,
   "role": "rf433",
   "caps": 0,
   "strapping": true,
   "available": false,
   "reason": "odbiornik/nadajnik 433 MHz"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 16,
   "role": "expander_int",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "przerwanie PCF8574 0x22 (wejścia)"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 17,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – zegar RMII 50 MHz"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 18,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – MDIO"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 19,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII TXD0"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 21,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII TX_EN"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 22,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII TXD1"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 23,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – MDC"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 25,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII RXD0"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 26,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII RXD1"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 27,
   "role": "eth",
   "caps": 0,
   "strapping": false,
   "available": false,
   "reason": "Ethernet – RMII CRS_DV"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": {
    "plugin": "esp32",
    "use": "din",
    "label": "gpio32"
   },
   "conflict": [],
   "warning": null,
   "gpio": 32,
   "role": "none",
   "caps": 59,
   "strapping": false,
   "available": true,
   "connector": "TEM/HUMI 3#"
  },
  {
   "no_pull": false,
   "ain_full_scale_mv": 0,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 33,
   "role": "none",
   "caps": 59,
   "strapping": false,
   "available": true,
   "connector": "TEM/HUMI 4#"
  },
  {
   "no_pull": true,
   "ain_full_scale_mv": 5000,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 34,
   "role": "none",
   "caps": 165,
   "strapping": false,
   "available": true,
   "connector": "A1 0–5 V"
  },
  {
   "no_pull": true,
   "ain_full_scale_mv": 5000,
   "owner": null,
   "conflict": [],
   "warning": null,
   "gpio": 35,
   "role": "none",
   "caps": 165,
   "strapping": false,
   "available": true,
   "connector": "A2 0–5 V"
  }
 ],
 "functions": [],
 "buses": {
  "onewire": [
   {
    "id": "ow1",
    "enabled": true,
    "gpio": 14
   }
  ],
  "rs485": [],
  "i2c": [],
  "expanders": [],
  "board_bus": {
   "sda": 4,
   "scl": 5,
   "hz": 400000,
   "reserved": [
    {
     "first": 34,
     "last": 34,
     "owner": "PCF8574 wejścia"
    },
    {
     "first": 36,
     "last": 36,
     "owner": "PCF8574 przekaźniki"
    }
   ]
  },
  "uart_units": [],
  "max": {
   "uart": 0,
   "onewire": 1,
   "i2c": 0
  }
 }
})json";

// GET /api/plugins/onewire/sensors.
inline constexpr const char *kOnewireSensors = R"json(
{
 "limits": {
  "per_hub": 20,
  "total": 20
 },
 "bus": {
  "enabled": true,
  "state": "ok",
  "scanning": false,
  "scanned": true,
  "last_scan_age_s": 340
 },
 "buses": [
  {
   "id": "ow1",
   "gpio": 14,
   "state": "ok",
   "sensors": 9,
   "present": 9,
   "lost": 0,
   "crc_errors": 0,
   "scanning": false,
   "too_many": false,
   "duplicate_roms": 0
  }
 ],
 "mqtt_enabled": false,
 "candidates": [
  {
   "rom": "28b4c73bb222074a",
   "sn": 2990262196,
   "family": "ds18b20",
   "name": "1W 28b4c73bb222074a",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28b4c73bb222074a",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 29.6,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28f49fa6b1220913",
   "sn": 2980487156,
   "family": "ds18b20",
   "name": "1W 28f49fa6b1220913",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28f49fa6b1220913",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 24,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "288ce9f6b1220903",
   "sn": 2985748876,
   "family": "ds18b20",
   "name": "1W 288ce9f6b1220903",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/288ce9f6b1220903",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 27.3,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28b2e1e4b12209fc",
   "sn": 2984567218,
   "family": "ds18b20",
   "name": "1W 28b2e1e4b12209fc",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28b2e1e4b12209fc",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 29.6,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28f23938612206a2",
   "sn": 1631074802,
   "family": "ds18b20",
   "name": "1W 28f23938612206a2",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28f23938612206a2",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 28.1,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28968837b2220706",
   "sn": 2989983894,
   "family": "ds18b20",
   "name": "1W 28968837b2220706",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28968837b2220706",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 29.8,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "289e07e7b12209f9",
   "sn": 2984707998,
   "family": "ds18b20",
   "name": "1W 289e07e7b12209f9",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/289e07e7b12209f9",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 28,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28d12a33b2220748",
   "sn": 2989697745,
   "family": "ds18b20",
   "name": "1W 28d12a33b2220748",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28d12a33b2220748",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 24.4,
     "age_s": 39
    }
   ]
  },
  {
   "rom": "28df45c4b1220929",
   "sn": 2982430175,
   "family": "ds18b20",
   "name": "1W 28df45c4b1220929",
   "duplicate": false,
   "sources": [
    {
     "kind": "bus",
     "target": "onewire/28df45c4b1220929",
     "bus": "ow1",
     "gpio": 14,
     "found": true,
     "present": true,
     "lost": false,
     "has_value": true,
     "temp": 29.9,
     "age_s": 39
    }
   ]
  }
 ]
})json";

} // namespace fixtures
