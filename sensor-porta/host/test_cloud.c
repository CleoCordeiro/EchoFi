/* Teste do envio ao Firebase no PC, com um "Firebase" falso no lugar do TLS. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "echofi_cloud.h"

int main(void)
{
    char j[512], s[ECHOFI_UID_MAX];
    echofi_event_t e = {.owner = "Ab12",
                        .ip = "192.168.1.185",
                        .door = 1,
                        .door_changed = 1,
                        .battery_mv = 2700,
                        .battery_pct = 50,
                        .air = 1,
                        .wakes = 7,
                        .awake_s = 9,
                        .reason = 3};
    assert(echofi_cloud_body(j, sizeof j, &e) > 0);
    assert(strstr(j, "\"owner\":\"Ab12\"") && strstr(j, "\"door\":\"open\"") && strstr(j, "\"door_at\":{\".sv\""));
    assert(strstr(j, "\"battery_pct\":50") && strstr(j, "\"air_off\":\"ok\"") && j[strlen(j) - 1] == '}');
    assert(strstr(j, "\"wakeups\":7,\"awake_s\":9,\"wake_reason\":3"));
    printf("%s\n", j);
    assert(echofi_cloud_body(j, 40, &e) == -1);
    e.door = -1, e.battery_mv = -1, e.air = 0, e.ip = NULL;
    assert(echofi_cloud_body(j, sizeof j, &e) > 0 && !strstr(j, "door") && !strstr(j, "battery"));

    assert(echofi_json_str("{\"a\": \"x\",\n \"id_token\" : \"abc.def\"}", "id_token", s, sizeof s) == 0);
    assert(!strcmp(s, "abc.def"));
    assert(echofi_json_str("{\"a\":\"xyz\"}", "a", s, 3) == -1);
    assert(echofi_owner_from_json("{\"wait_s\":60}", s) == 0);
    assert(echofi_owner_from_json("{\"owner\":\"Zz09\"}", s) == 1 && !strcmp(s, "Zz09"));
    assert(echofi_owner_from_json("{\"owner\":\"\"}", s) == 1 && !s[0]);
    assert(echofi_owner_from_json("{\"owner\":\"a/b\"}", s) == -1);
    assert(echofi_owner_from_json("{\"owner\":5}", s) == -1);
    assert(echofi_version_from_json("{\"di\":\"\",\"version\":1798800000}") == 1798800000u);
    assert(echofi_version_from_json("{\"version\": 7 }") == 7);
    assert(echofi_version_from_json("null") == 0);
    assert(echofi_version_from_json("{\"version\":99999999999}") == 0);
    assert(echofi_version_from_json("{\"version\":1.5e9}") == 0);
    puts("test_cloud: ok");
    return 0;
}
