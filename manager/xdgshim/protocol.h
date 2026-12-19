/*
 * protocol.h: opcode numbers of the Wayland interfaces xdgshim reads or writes.
 *
 * xdgshim forwards Wayland messages byte for byte and only decodes the few it changes, so it uses no libwayland:
 * these names stand for the request/event indexes of each interface as defined in the protocol XML files
 * (wayland.xml 1.20, xdg-shell.xml, text-input-unstable-v3.xml) and in LG's webOS protocols (webos-shell,
 * webos-foreign, text_model of webOS TV 9/10). Requests go client -> compositor, events compositor -> client.
 */
#ifndef XDGSHIM_PROTOCOL_H
#define XDGSHIM_PROTOCOL_H

#define WL_DISPLAY_ID 1 /* the wl_display object always has id 1 */

/* wl_display */
enum { WL_DISPLAY_SYNC = 0, WL_DISPLAY_GET_REGISTRY = 1 };
enum { WL_DISPLAY_ERROR = 0, WL_DISPLAY_DELETE_ID = 1 };

/* wl_registry */
enum { WL_REGISTRY_BIND = 0 };
enum { WL_REGISTRY_GLOBAL = 0 };

/* wl_callback */
enum { WL_CALLBACK_DONE = 0 };

/* wl_data_device_manager, wl_data_source, wl_data_device (clipboard / drag-and-drop, wayland.xml) */
enum { WL_DATA_DEVICE_MANAGER_CREATE_DATA_SOURCE = 0, WL_DATA_DEVICE_MANAGER_GET_DATA_DEVICE = 1 };
enum { WL_DATA_SOURCE_OFFER = 0, WL_DATA_SOURCE_DESTROY = 1, WL_DATA_SOURCE_SET_ACTIONS = 2 };
enum { WL_DATA_DEVICE_START_DRAG = 0, WL_DATA_DEVICE_SET_SELECTION = 1, WL_DATA_DEVICE_RELEASE = 2 };

/* wl_compositor */
enum { WL_COMPOSITOR_CREATE_SURFACE = 0, WL_COMPOSITOR_CREATE_REGION = 1 };

/* wl_surface */
enum {
	WL_SURFACE_DESTROY = 0,
	WL_SURFACE_ATTACH = 1,
	WL_SURFACE_DAMAGE = 2,
	WL_SURFACE_FRAME = 3,
	WL_SURFACE_SET_OPAQUE_REGION = 4,
	WL_SURFACE_COMMIT = 6,
	WL_SURFACE_DAMAGE_BUFFER = 9,
};

/* wl_region */
enum { WL_REGION_DESTROY = 0, WL_REGION_ADD = 1 };

/* wl_shm, wl_shm_pool, wl_buffer */
enum { WL_SHM_CREATE_POOL = 0 };
enum { WL_SHM_POOL_CREATE_BUFFER = 0, WL_SHM_POOL_DESTROY = 1, WL_SHM_POOL_RESIZE = 2 };
enum { WL_BUFFER_DESTROY = 0 };
enum { WL_BUFFER_RELEASE = 0 };

/* wl_subcompositor */
enum { WL_SUBCOMPOSITOR_GET_SUBSURFACE = 1 };

/* wl_seat, wl_pointer, wl_keyboard */
enum { WL_SEAT_GET_POINTER = 0, WL_SEAT_GET_KEYBOARD = 1 };
enum { WL_POINTER_SET_CURSOR = 0 };
enum { WL_POINTER_ENTER = 0, WL_POINTER_LEAVE = 1, WL_POINTER_MOTION = 2, WL_POINTER_BUTTON = 3, WL_POINTER_AXIS = 4 };
enum { WL_POINTER_AXIS_VERTICAL_SCROLL = 0 };
enum { WL_KEYBOARD_KEYMAP = 0, WL_KEYBOARD_ENTER = 1, WL_KEYBOARD_LEAVE = 2, WL_KEYBOARD_KEY = 3 };

/* wl_shell, wl_shell_surface (what LSM offers instead of xdg_wm_base) */
enum { WL_SHELL_GET_SHELL_SURFACE = 0 };
enum { WL_SHELL_SURFACE_PONG = 0, WL_SHELL_SURFACE_SET_TOPLEVEL = 3, WL_SHELL_SURFACE_SET_TITLE = 8 };
enum { WL_SHELL_SURFACE_PING = 0 };

/* xdg_wm_base, xdg_surface, xdg_toplevel, xdg_positioner, xdg_popup (what GTK asks for) */
enum { XDG_WM_BASE_CREATE_POSITIONER = 1, XDG_WM_BASE_GET_XDG_SURFACE = 2 };
enum { XDG_SURFACE_GET_TOPLEVEL = 1, XDG_SURFACE_GET_POPUP = 2 };
enum { XDG_SURFACE_CONFIGURE = 0 };
enum { XDG_TOPLEVEL_DESTROY = 0, XDG_TOPLEVEL_SET_TITLE = 2 };
enum { XDG_TOPLEVEL_CONFIGURE = 0, XDG_TOPLEVEL_CLOSE = 1 };
enum { XDG_TOPLEVEL_STATE_FULLSCREEN = 2, XDG_TOPLEVEL_STATE_ACTIVATED = 4 };
enum { XDG_POSITIONER_DESTROY = 0, XDG_POPUP_DESTROY = 0 };

/* wl_webos_shell, wl_webos_shell_surface */
enum { WL_WEBOS_SHELL_GET_SHELL_SURFACE = 1 };
/* wl_webos_shell_surface requests: set_location_hint 0, set_state 1, set_property 2, set_key_mask 3 (the order in
 * the TV's libwayland-webos-client.so.1); webos_key mask bits: home 1, back 2, exit 4, default 0xfffffff8 */
enum {
	WL_WEBOS_SHELL_SURFACE_SET_STATE = 1,
	WL_WEBOS_SHELL_SURFACE_SET_PROPERTY = 2,
	WL_WEBOS_SHELL_SURFACE_SET_KEY_MASK = 3
};
enum { WEBOS_KEY_MASK_BACK = 2, WEBOS_KEY_MASK_DEFAULT = 0xfffffff8u };
enum { WL_WEBOS_SHELL_SURFACE_STATE_CHANGED = 0, WL_WEBOS_SHELL_SURFACE_CLOSE = 2 };
enum {
	WL_WEBOS_SHELL_SURFACE_STATE_MINIMIZED = 1,
	WL_WEBOS_SHELL_SURFACE_STATE_FULLSCREEN = 3
}; /* wl_webos_shell_surface.state: default 0, minimized 1, maximized 2, fullscreen 3 */

/* wl_webos_foreign, wl_webos_exported, wl_webos_imported (video planes) */
enum { WL_WEBOS_FOREIGN_EXPORT_ELEMENT = 1, WL_WEBOS_FOREIGN_IMPORT_ELEMENT = 2 };
enum { WL_WEBOS_EXPORTED_SET_EXPORTED_WINDOW = 1, WL_WEBOS_EXPORTED_SET_PROPERTY = 3 };
enum { WL_WEBOS_EXPORTED_WINDOW_ID_ASSIGNED = 0 };
enum {
	WL_WEBOS_IMPORTED_DESTROY = 1,
	WL_WEBOS_IMPORTED_ATTACH_PUNCHTHROUGH = 2,
	WL_WEBOS_IMPORTED_DETACH_PUNCHTHROUGH = 3,
	WL_WEBOS_IMPORTED_ATTACH_SURFACE = 4,
};
enum {
	WL_WEBOS_IMPORTED_DESTINATION_REGION_CHANGED = 0,
	WL_WEBOS_IMPORTED_PUNCHTHROUGH_ATTACHED = 1,
	WL_WEBOS_IMPORTED_PUNCHTHROUGH_DETACHED = 2,
};

/* text_model_factory, text_model (the LG on-screen keyboard) */
enum { TEXT_MODEL_FACTORY_CREATE_TEXT_MODEL = 0 };
enum {
	TEXT_MODEL_ACTIVATE = 1,
	TEXT_MODEL_DEACTIVATE = 2,
	TEXT_MODEL_SET_CONTENT_TYPE = 5,
	TEXT_MODEL_COMMIT = 8,
	TEXT_MODEL_SHOW_INPUT_PANEL = 11,
	TEXT_MODEL_HIDE_INPUT_PANEL = 12,
};
enum {
	TEXT_MODEL_COMMIT_STRING = 0,
	TEXT_MODEL_PREEDIT_STRING = 1,
	TEXT_MODEL_DELETE_SURROUNDING_TEXT = 2,
	TEXT_MODEL_KEYSYM = 7,
	TEXT_MODEL_LEAVE = 9,
	TEXT_MODEL_INPUT_PANEL_STATE = 10,
	TEXT_MODEL_INPUT_PANEL_RECT = 11,
};

/* zwp_text_input_manager_v3, zwp_text_input_v3 (what GTK asks for) */
enum { ZWP_TEXT_INPUT_MANAGER_V3_DESTROY = 0, ZWP_TEXT_INPUT_MANAGER_V3_GET_TEXT_INPUT = 1 };
enum {
	ZWP_TEXT_INPUT_V3_DESTROY = 0,
	ZWP_TEXT_INPUT_V3_ENABLE = 1,
	ZWP_TEXT_INPUT_V3_DISABLE = 2,
	ZWP_TEXT_INPUT_V3_SET_SURROUNDING_TEXT = 3,
	ZWP_TEXT_INPUT_V3_SET_CONTENT_TYPE = 5,
	ZWP_TEXT_INPUT_V3_SET_CURSOR_RECTANGLE = 6,
	ZWP_TEXT_INPUT_V3_COMMIT = 7,
};
enum {
	ZWP_TEXT_INPUT_V3_ENTER = 0,
	ZWP_TEXT_INPUT_V3_PREEDIT_STRING = 2,
	ZWP_TEXT_INPUT_V3_COMMIT_STRING = 3,
	ZWP_TEXT_INPUT_V3_DELETE_SURROUNDING_TEXT = 4,
	ZWP_TEXT_INPUT_V3_DONE = 5,
};

#endif
