#include <stdio.h>
#include <string.h>

#include "echofi_settings.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    echofi_settings_t s;
    char j[200];
    echofi_settings_defaults(&s);
    CHECK(echofi_settings_valid(&s));
    CHECK(s.port == 49154 && s.rule.wait_s == 180 && s.di[0] == 0);

    strcpy(s.di, "e296de9c-34bf-e69a-6e16-e728c87fef44");
    strcpy(s.ip, "192.168.1.124");
    int n = echofi_settings_to_json(&s, j, sizeof j);
    char small[20];
    CHECK(n > 0 && echofi_settings_to_json(&s, small, sizeof small) == -1);

    echofi_settings_t r;
    echofi_settings_defaults(&r);
    CHECK(echofi_settings_from_json(&r, j) == 0);
    CHECK(memcmp(&r, &s, sizeof r) == 0);

    /* parcial, com espaços e quebras: só muda o que veio */
    CHECK(echofi_settings_from_json(&r, "{ \"wait_s\" :\n 240, \"max_tries\": 5 }") == 0);
    CHECK(r.rule.wait_s == 240 && r.rule.max_tries == 5 && r.rule.retry_s == 60);
    { /* polaridade do ímã: vai e volta pelo JSON */
        echofi_settings_t p = r, q = r;
        char pj[200];
        CHECK(p.door_inv == 0);
        CHECK(echofi_settings_from_json(&p, "{\"door_inv\": 1}") == 0 && p.door_inv == 1);
        CHECK(echofi_settings_to_json(&p, pj, sizeof pj) > 0);
        CHECK(echofi_settings_from_json(&q, pj) == 0 && q.door_inv == 1);
    }

    /* inválidos não mudam nada */
    echofi_settings_t before = r;
    CHECK(echofi_settings_from_json(&r, "{\"wait_s\": 5}") == -1);          /* abaixo do mínimo */
    CHECK(echofi_settings_from_json(&r, "{\"wait_s\": 99999}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"max_tries\": 0}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"max_tries\": 300}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"door_inv\": 2}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"port\": 70000}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"di\": \"nao-e-um-di\"}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"di\": \"E296DE9C-34BF-E69A-6E16-E728C87FEF44\"}") == -1); /* maiúsculas */
    CHECK(echofi_settings_from_json(&r, "{\"ip\": \"192.168.1.300\"}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"ip\": \"1.2.3\"}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"ip\": \"a\\\"b\"}") == -1);
    CHECK(echofi_settings_from_json(&r, "{\"wait_s\": \"180\"}") == -1);     /* texto no lugar de número */
    CHECK(memcmp(&r, &before, sizeof r) == 0);
    CHECK(echofi_settings_from_json(&r, "{\"di\": \"\", \"ip\": \"\"}") == 0 && r.di[0] == 0);

    /* pinos do ímã e do botão */
    uint32_t mask = 0x15F3C3C3u; /* sem P10/P11 */
    echofi_pins_t q = {-1, -1, 1};
    CHECK(echofi_pins_from_json(&q, "{\"wait_s\":60}", mask) == 0 && q.door == -1 && q.btn == -1 && q.pull == 1);
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":8,\"btn_pin\":20}", mask) == 0 && q.door == 8 && q.btn == 20);
    CHECK(echofi_pins_from_json(&q, "{\"door_pull\":2}", mask) == 0 && q.door == 8 && q.pull == 2);
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":20,\"btn_pin\":8}", mask) == 0 && q.door == 20 && q.btn == 8); /* troca */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":8}", mask) == -1);   /* já é o botão */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":10}", mask) == -1);  /* serial */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":32}", mask) == -1);
    CHECK(echofi_pins_from_json(&q, "{\"door_pull\":3}", mask) == -1);
    CHECK(q.door == 20 && q.btn == 8 && q.pull == 2);
    CHECK(echofi_pins_from_json(&q, "{\"btn_pin\":255}", mask) == 0 && q.btn == -1);

    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
