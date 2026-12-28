#include <stdio.h>
#include <string.h>

#include "echofi_settings.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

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
    CHECK(echofi_settings_from_json(&r, "{\"wait_s\": 5}") == -1); /* abaixo do mínimo */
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
    CHECK(echofi_settings_from_json(&r, "{\"wait_s\": \"180\"}") == -1); /* texto no lugar de número */
    CHECK(memcmp(&r, &before, sizeof r) == 0);
    CHECK(echofi_settings_from_json(&r, "{\"di\": \"\", \"ip\": \"\"}") == 0 && r.di[0] == 0);

    /* pinos do ímã e do botão */
    uint32_t mask = 0x15F3C3C3u; /* sem P10/P11 */
    echofi_pins_t q = {-1, -1, 1};
    CHECK(echofi_pins_from_json(&q, "{\"wait_s\":60}", mask) == 0 && q.door == -1 && q.btn == -1 && q.pull == 1);
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":8,\"btn_pin\":20}", mask) == 0 && q.door == 8 && q.btn == 20);
    CHECK(echofi_pins_from_json(&q, "{\"door_pull\":2}", mask) == 0 && q.door == 8 && q.pull == 2);
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":20,\"btn_pin\":8}", mask) == 0 && q.door == 20 &&
          q.btn == 8); /* troca */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":8}", mask) == -1); /* já é o botão */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":10}", mask) == -1); /* serial */
    CHECK(echofi_pins_from_json(&q, "{\"door_pin\":32}", mask) == -1);
    CHECK(echofi_pins_from_json(&q, "{\"door_pull\":3}", mask) == -1);
    CHECK(q.door == 20 && q.btn == 8 && q.pull == 2);
    CHECK(echofi_pins_from_json(&q, "{\"btn_pin\":255}", mask) == 0 && q.btn == -1);

    /* resposta da busca, com os nomes guardados no sensor */
    echofi_found_t a[3] = {{"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22", "192.168.1.106", 49154},
                           {"e296de9c-34bf-e69a-6e16-e728c87fef44", "192.168.1.183", 49154},
                           {"00000000-0000-0000-0000-000000007120", "192.168.1.190", 49154}};
    const char *nomes = "{\"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22\":\"Su\u00edte \\\"A\\\"\","
                        "\"e296de9c-34bf-e69a-6e16-e728c87fef44\":\"1234567890123456789012\u00e9\u00e9\u00e9\u00e9\"}";
    char js[640];
    CHECK(echofi_found_to_json(a, 3, nomes, "{", js, sizeof js) == (int) strlen(js));
    CHECK(strstr(js, "\"name\":\"Su\u00edte \\\"A\\\"\"}") != NULL);
    CHECK(strstr(js, "\"name\":\"1234567890123456789012\u00e9\u00e9\"}") != NULL); /* 24 caracteres */
    CHECK(strstr(js, "7120\",\"ip\":\"192.168.1.190\",\"port\":49154,\"name\":\"Ar-condicionado\"}]}") != NULL);
    CHECK(echofi_found_to_json(a, 3, NULL, "{\"ok\":true,", js, sizeof js) > 0 &&
          !strncmp(js, "{\"ok\":true,\"found\":[{", 21));
    CHECK(echofi_found_to_json(a, 0, nomes, "{", js, sizeof js) > 0 && !strcmp(js, "{\"found\":[]}"));
    /* apertado: perde o nome antes de perder aparelho, e nunca sai JSON cortado */
    int generico = echofi_found_to_json(a, 3, NULL, "{", js, sizeof js);
    CHECK(echofi_found_to_json(a, 3, nomes, "{", js, (size_t) generico + 1) > 0);
    CHECK(strstr(js, "9d22") && strstr(js, "ef44") && strstr(js, "7120"));
    for (size_t m = 1; m < 420; m++) {
        int l = echofi_found_to_json(a, 3, nomes, "{", js, m);
        CHECK(l == -1 || ((size_t) l < m && !strcmp(js + l - 2, "]}")));
    }

    /* pilhas: calibração de fábrica do BK7238 (1 V = 1138, 2 V = 2281); o P20 vê metade */
    CHECK(echofi_battery_mv(1138, 1138, 2281) == 2000);
    CHECK(echofi_battery_mv(2281, 1138, 2281) == 4000);
    CHECK(echofi_battery_mv(1709, 1138, 2281) == 2998);
    CHECK(echofi_battery_mv(0, 1138, 2281) == -1 && echofi_battery_mv(-3, 1138, 2281) == -1);
    CHECK(echofi_battery_mv(1500, 2281, 2281) == -1);
    CHECK(echofi_battery_pct(-1) == -1 && echofi_battery_pct(2400) == 0 && echofi_battery_pct(3000) == 100);
    CHECK(echofi_battery_pct(2700) == 50);

    echofi_settings_t remote = s, kept;
    CHECK(echofi_settings_from_remote(&remote, "{\"versao\":5,\"wait_s\":90,\"door_inv\":1}") == 0);
    CHECK(remote.rule.wait_s == 90 && !strcmp(remote.ip, s.ip) &&
          remote.door_inv == s.door_inv); /* só os campos da nuvem */
    CHECK(echofi_settings_from_remote(&remote, "{\"di\":\"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22\",\"versao\":6}") == 0);
    CHECK(!remote.ip[0] && remote.port == 49154 && remote.rule.wait_s == 90);
    CHECK(echofi_settings_from_remote(&remote, "{\"ip\":\"192.168.1.106\",\"port\":49155}") == 0);
    CHECK(!strcmp(remote.ip, "192.168.1.106") && remote.port == 49155);
    CHECK(echofi_settings_from_remote(&remote, "{\"wait_s\":90}") == 0 && !strcmp(remote.ip, "192.168.1.106") &&
          remote.port == 49155); /* sem endereço na resposta, fica o que tem */
    kept = remote;
    CHECK(echofi_settings_from_remote(&remote, "{\"wait_s\":5}") == -1 && !memcmp(&remote, &kept, sizeof remote));

    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
