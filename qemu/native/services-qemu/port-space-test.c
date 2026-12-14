#include "port_space.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct sv_port_space space = {0};
    uint64_t value;
    int64_t owned = sv_new_port(&space, 1);
    int64_t other = sv_new_port(&space, 2);
    assert(owned > 0 && other == owned); /* Identical names may refer to different ports. */
    assert(!sv_send_port(&space, 2, other, 11));
    assert(sv_recv_port(&space, 1, owned, &value) == -11);
    int64_t alias = sv_grant_right(&space, 1, 2, owned, SV_RECEIVE);
    assert(alias > 0 && alias != other);
    assert(sv_grant_right(&space, 2, 1, alias, SV_RECEIVE) == -13);
    int64_t moved = sv_grant_right(&space, 2, 3, alias, SV_SEND);
    assert(moved > 0);
    assert(!sv_send_port(&space, 3, moved, 22));
    assert(!sv_recv_port(&space, 1, owned, &value) && value == 22);
    assert(sv_recv_port(&space, 2, alias, &value) == -13);
    assert(sv_destroy_port(&space, 2, alias) == -13);
    assert(!sv_destroy_port(&space, 1, owned));
    int64_t reallocated = sv_new_port(&space, 1);
    assert(reallocated > 0 && reallocated != owned);
    assert(sv_send_port(&space, 2, alias, 33) == -3);
    assert(sv_consume_dead(&space, 2) == alias && sv_consume_dead(&space, 2) == -11);
    assert(sv_consume_dead(&space, 3) == moved && sv_consume_dead(&space, 3) == -11);
    assert(!sv_recv_port(&space, 2, other, &value) && value == 11);
    sv_drop_names(&space, 2);
    int64_t new_other = sv_new_port(&space, 2);
    assert(new_other > 0 && new_other != other);
    assert(sv_send_port(&space, 2, other, 0) == -3);
    puts("[HOST] PASS Mach port namespaces, SEND copy, RECEIVE ACL, generation and dead-name events");
    return 0;
}
