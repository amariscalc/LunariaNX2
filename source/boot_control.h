#pragma once
#include <stdatomic.h>
#include <stdbool.h>

/* The main thread owns input and graphics. Only counters and the cancellation
 * request are shared while the application thread owns its VM and log. */
typedef struct {
    atomic_bool cancel;
    atomic_uint loaded,completed,steps;
    unsigned jni_steps; /* Read only after joining the worker. */
    char summary[256];
} BootControl;

static inline bool boot_cancelled(BootControl *control)
{
    return control && atomic_load(&control->cancel);
}
