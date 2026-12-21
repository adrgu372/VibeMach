#ifndef VIBEMACH_PORT_SPACE_H
#define VIBEMACH_PORT_SPACE_H

#include "abi/port_calls.h"

#define SV_PORTS 8u
#define SV_NAMES 12u
#define SV_QUEUE 8u
#include "sched.h"
#define SV_TASKS VM_PROCS

enum sv_right { SV_SEND = 1u, SV_RECEIVE = 2u, SV_DEAD = 4u };

struct sv_name {
    uint32_t generation;
    uint8_t object, rights;
};

struct sv_message {
    unsigned exceptional;
    union {
        uint64_t value;
        struct vm_exception exception;
    } payload;
};

struct sv_port {
    unsigned owner, head, count;
    struct sv_message queue[SV_QUEUE];
};

struct sv_port_space {
    struct sv_port ports[SV_PORTS];
    struct sv_name local[SV_TASKS][SV_NAMES];
};

/* Port names identify namespace entries, not global objects. A dead name
 * retains its generation until the observer consumes its notification. The
 * scheduler lock covers namespace changes and message queues. */
static inline uint64_t sv_handle(const struct sv_name *name, unsigned index) {
    return (uint64_t)name->generation << 32 | (index + 1);
}

static inline struct sv_name *sv_lookup_name(struct sv_port_space *space, unsigned task, uint64_t handle) {
    uint32_t index = (uint32_t)handle;
    if (task >= SV_TASKS || !index || index > SV_NAMES) return 0;
    struct sv_name *name = &space->local[task][index - 1];
    return name->rights && sv_handle(name, index - 1) == handle ? name : 0;
}

static inline struct sv_port *sv_get_port(struct sv_port_space *space, const struct sv_name *name) {
    if (!name || !name->object || name->object > SV_PORTS) return 0;
    struct sv_port *port = &space->ports[name->object - 1];
    return port->owner ? port : 0;
}

static inline int64_t sv_reserve_name(struct sv_port_space *space, unsigned task,
                                      unsigned object, unsigned rights) {
    if (task >= SV_TASKS || !object || object > SV_PORTS) return -22;
    unsigned index;
    for (index = 0; index < SV_NAMES; index++) {
        struct sv_name *name = &space->local[task][index];
        if (name->rights && name->object == object) return (int64_t)sv_handle(name, index);
    }
    for (index = 0; index < SV_NAMES; index++) {
        struct sv_name *name = &space->local[task][index];
        if (name->rights || name->generation == 0x7fffffffu) continue;
        name->generation++;
        name->object = (uint8_t)object;
        name->rights = (uint8_t)rights;
        return (int64_t)sv_handle(name, index);
    }
    return -28;
}

static inline int64_t sv_new_port(struct sv_port_space *space, unsigned task) {
    if (task >= SV_TASKS) return -22;
    for (unsigned i = 0; i < SV_PORTS; i++) {
        struct sv_port *port = &space->ports[i];
        if (port->owner) continue;
        int64_t handle = sv_reserve_name(space, task, i + 1, SV_SEND | SV_RECEIVE);
        if (handle > 0) *port = (struct sv_port){ .owner = task + 1 };
        return handle;
    }
    return -28;
}

static inline int64_t sv_grant_right(struct sv_port_space *space, unsigned from, unsigned to,
                                     uint64_t handle, unsigned required) {
    struct sv_name *name = sv_lookup_name(space, from, handle);
    if (!sv_get_port(space, name)) return -3;
    if (!(name->rights & required)) return -13;
    return sv_reserve_name(space, to, name->object, SV_SEND);
}

static inline int sv_push(struct sv_port *port, struct sv_message msg) {
    if (port->count == SV_QUEUE) return -11;
    port->queue[(port->head + port->count) % SV_QUEUE] = msg;
    port->count++;
    return 0;
}

static inline int sv_pop(struct sv_port *port, unsigned exceptional, struct sv_message *out) {
    if (!port->count) return -11;
    const struct sv_message *head = &port->queue[port->head];
    if (head->exceptional != exceptional) return -71;
    *out = *head;
    port->head = (port->head + 1) % SV_QUEUE;
    port->count--;
    return 0;
}

static inline int sv_send_port(struct sv_port_space *space, unsigned task, uint64_t handle,
                               uint64_t value) {
    const struct sv_name *name = sv_lookup_name(space, task, handle);
    struct sv_port *port = sv_get_port(space, name);
    if (!port) return -3;
    if (!(name->rights & SV_SEND)) return -13;
    return sv_push(port, (struct sv_message){ .payload.value = value });
}

static inline int sv_receive(struct sv_port_space *space, unsigned task, uint64_t handle,
                              unsigned exceptional, struct sv_message *out) {
    const struct sv_name *name = sv_lookup_name(space, task, handle);
    struct sv_port *port = sv_get_port(space, name);
    if (!port) return -3;
    if (!(name->rights & SV_RECEIVE)) return -13;
    return sv_pop(port, exceptional, out);
}

static inline int sv_recv_port(struct sv_port_space *space, unsigned task, uint64_t handle,
                               uint64_t *value) {
    struct sv_message message;
    int result = sv_receive(space, task, handle, 0, &message);
    if (!result) *value = message.payload.value;
    return result;
}

static inline int sv_notify_exception(struct sv_port_space *space, unsigned task, uint64_t handle,
                                       struct vm_exception exception) {
    const struct sv_name *name = sv_lookup_name(space, task, handle);
    struct sv_port *port = sv_get_port(space, name);
    if (!port) return -3;
    if (!(name->rights & SV_RECEIVE)) return -13;
    return sv_push(port, (struct sv_message){ .exceptional = 1, .payload.exception = exception });
}

static inline int sv_destroy_port(struct sv_port_space *space, unsigned task, uint64_t handle) {
    const struct sv_name *name = sv_lookup_name(space, task, handle);
    struct sv_port *port = sv_get_port(space, name);
    if (!port) return -3;
    if (!(name->rights & SV_RECEIVE)) return -13;
    unsigned object = name->object;
    for (unsigned owner = 0; owner < SV_TASKS; owner++) {
        for (unsigned index = 0; index < SV_NAMES; index++) {
            struct sv_name *entry = &space->local[owner][index];
            if (entry->object != object) continue;
            entry->object = 0;
            entry->rights = owner == task ? 0 : SV_DEAD;
        }
    }
    *port = (struct sv_port){0};
    return 0;
}

static inline int64_t sv_consume_dead(struct sv_port_space *space, unsigned task) {
    if (task >= SV_TASKS) return -22;
    for (unsigned i = 0; i < SV_NAMES; i++) {
        struct sv_name *name = &space->local[task][i];
        if (name->rights != SV_DEAD) continue;
        name->rights = 0;
        return (int64_t)sv_handle(name, i);
    }
    return -11;
}

static inline void sv_drop_names(struct sv_port_space *space, unsigned task) {
    for (unsigned i = 0; i < SV_NAMES; i++) {
        struct sv_name *name = &space->local[task][i];
        if (name->rights & SV_RECEIVE) sv_destroy_port(space, task, sv_handle(name, i));
        name->object = 0;
        name->rights = 0;
    }
}

#endif
