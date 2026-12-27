/* When the sensor accepts an update asked by the app (echofi_update). */
#include <assert.h>
#include <stdio.h>

#include "echofi_update.h"

int main(void)
{
    echofi_update_t u = {0};
    int ch;
    assert(!echofi_update_request(&u, "{\"version\":5,\"di\":\"\"}", 1) && !u.id);
    assert(echofi_update_request(&u, "{\"version\":5,\"update\":2,\"update_id\":100}", 1));
    assert(u.id == 100 && u.version == 2);
    assert(!echofi_update_request(&u, "{\"update\":2,\"update_id\":100}", 1));
    assert(!echofi_update_due(&u, 1, 50, 1, &ch) && !ch); /* door open: the air comes first */
    assert(!echofi_update_due(&u, 1, -1, 0, &ch) && !ch); /* no battery reading */
    assert(!echofi_update_due(&u, 1, 10, 0, &ch) && ch && u.state == ECHOFI_UPD_BATTERY);
    assert(!echofi_update_due(&u, 1, 10, 0, &ch) && !ch);
    assert(echofi_update_due(&u, 1, 60, 0, &ch) && !ch);

    echofi_update_started(&u); /* a door that opens doesn't count */
    echofi_update_ended(&u, ECHOFI_UPD_NET, 1);
    assert(u.tries == 0 && u.state == ECHOFI_UPD_WAITING);
    for (int i = 0; i < ECHOFI_UPDATE_TRIES; i++) {
        assert(echofi_update_due(&u, 1, 60, 0, &ch));
        echofi_update_started(&u);
        echofi_update_ended(&u, ECHOFI_UPD_NET, 0);
    }
    assert(u.state == ECHOFI_UPD_FAILED && !echofi_update_due(&u, 1, 60, 0, &ch) && !ch);
    /* asking again starts over */
    assert(echofi_update_request(&u, "{\"update\":2,\"update_id\":101}", 1) && !u.tries);
    /* a battery that died in the middle counts, and gives up in the end */
    for (int i = 0; i < ECHOFI_UPDATE_TRIES; i++) echofi_update_started(&u);
    assert(!echofi_update_due(&u, 1, 60, 0, &ch) && ch && u.state == ECHOFI_UPD_FAILED);
    /* same or older than what runs, or cancelled: forgotten */
    assert(echofi_update_request(&u, "{\"update\":2,\"update_id\":101}", 2) && !u.id);
    assert(!echofi_update_request(&u, "{\"update\":1,\"update_id\":102}", 2) && !u.id);
    echofi_update_request(&u, "{\"update\":3,\"update_id\":103}", 2);
    assert(echofi_update_request(&u, "{\"version\":9}", 2) && !u.id);
    puts("test_update: ok");
    return 0;
}
