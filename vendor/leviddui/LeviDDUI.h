/*
 * LeviDDUI — native OreUI / Data-Driven UI (DDUI) SDK for Minecraft Bedrock on LeviLauncher Android.
 *
 * Stable C ABI exported by the LeviDDUI runtime mod (libLeviDDUI.so). Other native mods obtain the
 * function table at run time (see LeviDDUI.hpp: levi::ddui::api()) and never link against the
 * runtime, so load order does not matter and a missing runtime is a recoverable condition.
 *
 * Threading
 *   - Every function is thread-safe. Calls that change what the player sees are queued and applied
 *     on the game's client thread at the next frame (typically < 20 ms later).
 *   - Callbacks run on the game's client thread, never while LeviDDUI holds an internal lock, so a
 *     callback may call any API function. Keep callbacks short; they run inside the game frame.
 *   - destroyForm() / releaseOwner() guarantee that no callback for the affected forms starts after
 *     they return and wait for a callback that is running on another thread.
 *
 * Strings are UTF-8 and NUL-terminated. Pointers inside LeviDduiEvent are valid only for the
 * duration of the callback.
 *
 * ABI rules: new members are only appended; check LeviDduiApi.structSize before using members that
 * are newer than the ABI version you compiled against.
 */
#ifndef LEVI_DDUI_H
#define LEVI_DDUI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
#define LEVI_DDUI_EXPORT __attribute__((visibility("default")))
#else
#define LEVI_DDUI_EXPORT
#endif

#define LEVI_DDUI_ABI_VERSION 1u
#define LEVI_DDUI_API_MAGIC 0x4C444455u /* 'LDDU' */
#define LEVI_DDUI_GETAPI_SYMBOL "LeviDDUI_GetApi"
#define LEVI_DDUI_ENV_POINTER "LEVI_DDUI_API" /* process env: "0x<address of LeviDduiApi>" */

typedef uint64_t LeviDduiForm; /* 0 = invalid */
typedef uint64_t LeviDduiToken; /* timers / raw subscriptions; 0 = invalid */

/* Result codes (>= 0 success). */
enum {
    LEVI_DDUI_OK = 0,
    LEVI_DDUI_E_INVALID_ARG = -1,
    LEVI_DDUI_E_NOT_FOUND = -2,
    LEVI_DDUI_E_STATE = -3,       /* e.g. setting a property of a destroyed form */
    LEVI_DDUI_E_SPEC = -4,        /* spec JSON rejected; see error buffer */
    LEVI_DDUI_E_UNAVAILABLE = -5, /* not in a world, or the game build is not supported */
    LEVI_DDUI_E_LIMIT = -6,       /* too many forms / timers / subscriptions */
    LEVI_DDUI_E_BUFFER = -7       /* output buffer too small; return value of getState is the size */
};

/* status() bits */
enum {
    LEVI_DDUI_STATUS_BINDINGS = 1u << 0, /* game functions resolved and validated */
    LEVI_DDUI_STATUS_HOOKS = 1u << 1,    /* hooks installed */
    LEVI_DDUI_STATUS_IN_WORLD = 1u << 2, /* client network handler captured: forms can be shown */
    LEVI_DDUI_STATUS_FRAME_PUMP = 1u << 3 /* per-frame pump is running on the client thread */
};

/* Event types */
enum {
    LEVI_DDUI_EV_SHOWN = 1,         /* the client accepted the screen */
    LEVI_DDUI_EV_CLOSED = 2,        /* screen closed; closeReason says why */
    LEVI_DDUI_EV_BUTTON = 3,        /* button / row button / image / message-box button pressed */
    LEVI_DDUI_EV_VALUE_CHANGED = 4, /* the player changed a toggle, slider, dropdown or text field */
    LEVI_DDUI_EV_REJECTED = 5,      /* show() was refused by the client (closeReason: UserBusy / InvalidForm) */
    LEVI_DDUI_EV_TIMER = 6,         /* timer tick (LeviDduiApi.addTimer) */
    LEVI_DDUI_EV_RAW_UPDATE = 7,    /* raw subscription: client wrote a data store path */
    LEVI_DDUI_EV_RAW_CLOSED = 8     /* raw subscription: client closed a raw screen (formId field) */
};

/* Value kinds in events */
enum { LEVI_DDUI_VALUE_NONE = 0, LEVI_DDUI_VALUE_BOOL = 1, LEVI_DDUI_VALUE_NUMBER = 2, LEVI_DDUI_VALUE_STRING = 3 };

/* Close reasons: 0..4 are the game's DataDrivenScreenClosedReason values. */
enum {
    LEVI_DDUI_CLOSE_PROGRAMMATIC = 0,     /* closeForm() / form replaced */
    LEVI_DDUI_CLOSE_PROGRAMMATIC_ALL = 1,
    LEVI_DDUI_CLOSE_CLIENT_CANCELED = 2,  /* the player backed out / tapped close */
    LEVI_DDUI_CLOSE_USER_BUSY = 3,        /* another screen was open */
    LEVI_DDUI_CLOSE_INVALID_FORM = 4,     /* the client does not know the screen id */
    LEVI_DDUI_CLOSE_CLOSE_BUTTON = 100,   /* the form's own close button */
    LEVI_DDUI_CLOSE_MESSAGE_BUTTON = 101, /* a message-box button closed the box */
    LEVI_DDUI_CLOSE_LEFT_WORLD = 102,     /* the world/connection ended while it was open */
    LEVI_DDUI_CLOSE_DESTROYED = 103,      /* reserved: a destroyed form receives no further events */
    LEVI_DDUI_CLOSE_UNKNOWN = 255
};

typedef struct LeviDduiEvent {
    uint32_t structSize;
    uint32_t type;           /* LEVI_DDUI_EV_* */
    LeviDduiForm form;       /* 0 for timer / raw events */
    const char* controlId;   /* control id, "$close", "button1".."button3" (or the button's id); "" if none */
    const char* property;    /* "toggled", "value", "text", "onClick"; "" if none */
    uint32_t valueKind;      /* LEVI_DDUI_VALUE_* */
    int32_t boolValue;
    double numberValue;
    const char* stringValue; /* "" unless valueKind == STRING */
    uint32_t closeReason;    /* LEVI_DDUI_CLOSE_* for CLOSED / REJECTED */
    int32_t index;           /* message box button 1..3, layout index of the control, or row button index; -1 */
    uint32_t formId;         /* wire form id (raw events / diagnostics) */
    LeviDduiToken token;     /* timer / raw subscription token */
    const char* store;       /* raw: data store name */
    const char* storeProperty; /* raw: data store property */
    const char* path;        /* raw: path written by the client */
} LeviDduiEvent;

typedef void (*LeviDduiCallback)(void* userData, const LeviDduiEvent* event);

typedef struct LeviDduiApi {
    uint32_t magic;       /* LEVI_DDUI_API_MAGIC */
    uint32_t abiVersion;  /* LEVI_DDUI_ABI_VERSION of the runtime */
    uint32_t structSize;  /* sizeof(LeviDduiApi) of the runtime */
    uint32_t reserved;

    const char* (*runtimeVersion)(void);
    uint32_t (*status)(void);
    /* Copies a one-line human readable status into buf; returns the full length. */
    int32_t (*statusText)(char* buf, uint32_t bufLen);

    /* Forms ---------------------------------------------------------------------------------- */
    /* ownerId: your mod id (getSelf().getId()); specJson: docs/reference/FORM_SPEC.md.
       On error returns 0 and writes a message to errBuf (may be NULL). */
    LeviDduiForm (*createForm)(const char* ownerId, const char* specJson, LeviDduiCallback callback, void* userData,
                               char* errBuf, uint32_t errLen);
    int32_t (*showForm)(LeviDduiForm form);
    int32_t (*closeForm)(LeviDduiForm form);
    int32_t (*destroyForm)(LeviDduiForm form);
    int32_t (*isShowing)(LeviDduiForm form); /* 1 showing, 0 not, < 0 error */
    /* Replace the whole layout (re-published to the client if the form is open). */
    int32_t (*updateSpec)(LeviDduiForm form, const char* specJson, char* errBuf, uint32_t errLen);
    /* Live property changes. controlId may be "$title", "$body" (message box), "$close" or a control id. */
    int32_t (*setBool)(LeviDduiForm form, const char* controlId, const char* property, int32_t value);
    int32_t (*setNumber)(LeviDduiForm form, const char* controlId, const char* property, double value);
    int32_t (*setString)(LeviDduiForm form, const char* controlId, const char* property, const char* value);
    /* JSON object {"controlId": value, ...} of every toggle, slider, dropdown and text field.
       Returns the length (excluding NUL); returns LEVI_DDUI_E_BUFFER (buf set to "") when bufLen is too small; call with buf=NULL to get the size. */
    int32_t (*getState)(LeviDduiForm form, char* buf, uint32_t bufLen);

    /* Timers: callback(EV_TIMER) every intervalMs (>= 50) on the client thread while in a world. */
    LeviDduiToken (*addTimer)(const char* ownerId, uint32_t intervalMs, LeviDduiCallback callback, void* userData);
    int32_t (*removeTimer)(LeviDduiToken token);

    /* Raw DDUI layer ----------------------------------------------------------------------------
       For screens defined by resource packs (ddui/root, ddui/composition, ddui/styling) or any other
       data-store driven UI. These calls send exactly what a server would send. */
    int32_t (*rawShowScreen)(const char* screenId, uint32_t formId, int32_t hasDataInstanceId, uint32_t dataInstanceId);
    int32_t (*rawCloseScreen)(int32_t hasFormId, uint32_t formId);
    /* DataStoreChange: replace store.property with a JSON value (objects become maps, arrays lists). */
    int32_t (*rawSetProperty)(const char* store, const char* property, const char* valueJson, char* errBuf,
                              uint32_t errLen);
    /* DataStoreUpdate: set one path; kind = LEVI_DDUI_VALUE_BOOL / NUMBER / STRING. */
    int32_t (*rawUpdatePath)(const char* store, const char* property, const char* path, uint32_t kind,
                             int32_t boolValue, double numberValue, const char* stringValue);
    /* DataStoreRemoval: removes a whole store on the client. Refuses "minecraft". */
    int32_t (*rawRemoveStore)(const char* store);
    int32_t (*rawReload)(void);
    /* Receive the client's writes to store/property* (prefix match) and closes of formIds you
       showed with rawShowScreen. consume != 0 keeps those packets from reaching the server. */
    LeviDduiToken (*rawSubscribe)(const char* ownerId, const char* store, const char* propertyPrefix, int32_t consume,
                                  LeviDduiCallback callback, void* userData);
    int32_t (*rawUnsubscribe)(LeviDduiToken token);

    /* Destroy every form, timer and subscription of an owner (call from your disable()). */
    int32_t (*releaseOwner)(const char* ownerId);
} LeviDduiApi;

/* Exported by libLeviDDUI.so. Returns NULL if abiVersion is newer than the runtime. */
LEVI_DDUI_EXPORT const LeviDduiApi* LeviDDUI_GetApi(uint32_t abiVersion);

#ifdef __cplusplus
}
#endif

#endif /* LEVI_DDUI_H */
