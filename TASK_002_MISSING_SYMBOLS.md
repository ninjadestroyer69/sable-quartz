# TASK_002_MISSING_SYMBOLS

**Method (VERIFIED):** extracted function names declared in `game/plat.h` (124 unique names) and compared against names defined in `platforms/android/src/platform/plat_android.c` (30 matched). Build/link not run; this is a symbol audit.

## Summary
- Declared in `game/plat.h`: 124
- Present in android scaffold (`plat_android.c`): 30
- Missing: 94

## Missing by category

### FS (23)
- plat_open
- plat_read
- plat_pread
- plat_seek
- plat_close
- plat_write
- plat_mkdir
- plat_rmdir
- plat_remove
- plat_rename
- plat_stat
- plat_dir_open
- plat_dir_read
- plat_dir_close
- plat_sys_open
- plat_sys_read
- plat_sys_pread
- plat_sys_seek
- plat_sys_close
- plat_sys_stat
- plat_sys_dir_open
- plat_sys_dir_read
- plat_sys_dir_close

### Input/window/cursor (15)
- plat_pad_read
- plat_key_char
- plat_keyboard_flags
- plat_keyboard_language
- plat_keys
- plat_mouse
- plat_mouse_capture
- plat_mouse_warp
- plat_focus
- plat_focus_pause
- plat_surface_size
- plat_window_title
- plat_cursor_load
- plat_cursor_load_exe
- plat_cursor_show

### Joystick / FFB (20)
- plat_joy_enumerate
- plat_joy_info
- plat_joy_state
- plat_joy_sample
- plat_joy_can_sample
- plat_joy_xpad
- plat_joy_memory
- plat_joy_memory_save
- plat_ffb_device
- plat_ffb_device_info
- plat_ffb_actuators
- plat_ffb_create
- plat_ffb_update
- plat_ffb_start
- plat_ffb_stop
- plat_ffb_release
- plat_ffb_free
- plat_ffb_last_result
- plat_ffb_leds
- plat_ffb_record_settings

### Net (17)
- plat_net_available
- plat_net_resolve
- plat_net_resolve_family
- plat_net_gateway
- plat_net_gateway6
- plat_udp_open
- plat_udp_local
- plat_udp_families
- plat_udp_send
- plat_udp_recv
- plat_udp_close
- plat_tcp_connect
- plat_tcp_state
- plat_tcp_send
- plat_tcp_recv
- plat_tcp_close
- plat_random

### Text input (3)
- plat_text_start
- plat_text_poll
- plat_text_cancel

### Memory/misc (16)
- plat_heap_info
- plat_heap_size
- plat_heap_used
- plat_large_info
- plat_large_malloc
- plat_mspace_create
- plat_mspace_destroy
- plat_mspace_malloc
- plat_mspace_realloc
- plat_mspace_free
- plat_block_range
- plat_block_size
- plat_kept_cursors_dir
- plat_ttf_atlas
- plat_close_asked
- plat_close_hold

## Notes
- This is a name-level audit; signature compatibility and behavior still require compile/link tests (NOT RUN).
- Some symbols may be platform-specific no-ops on Android but must exist for link.
