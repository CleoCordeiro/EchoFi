/* EchoFi: inserido pelo build.sh em src/hal/bk7231/hal_ota_bk7231.c no lugar da
 * gravação da OTA do OpenBeken. Todo caminho de atualização por Wi-Fi (POST
 * /api/ota e o download por URL) passa por init_ota/add_otadata/close_ota. */
#include "echofi_fw.h"
/* quem inclui traz antes our_lfs.h e echofi_fw_key.h (gerado pelo build.sh) */

/* os 32 KB finais da área de OTA são o LittleFS (chave do ar e ajustes) */
#define ECHOFI_OTA_LIMIT (LFS_BLOCKS_END - 0x8000)

static echofi_fw g_fw;
static uint8_t *g_fw_sector = 0;
static echofi_fw_err g_fw_result = ECHOFI_FW_OK;

void close_ota();

/* usado pelo driver: um segundo envio recusado zera o progresso da OTA, mas este não */
int echofi_ota_active(void) { return g_fw_sector != 0; }

/* Toda gravação de arquivo (LittleFS) deixa a flash protegida de novo, e uma escrita protegida é
 * ignorada sem erro. Por isso cada operação libera, grava e protege sem ser interrompida. Até 256
 * bytes por vez o SDK não usa o modo de página, que é global. */
#define FW_WRITE_MAX 256u

static void fw_protect(int protect)
{
	flash_ctrl(CMD_FLASH_SET_PROTECT, &protect);
}
static void fw_erase(uint32_t a)
{
	GLOBAL_INT_DECLARATION();
	GLOBAL_INT_DISABLE();
	fw_protect(FLASH_PROTECT_NONE);
	flash_ctrl(CMD_FLASH_WRITE_ENABLE, (void *)0);
	flash_ctrl(CMD_FLASH_ERASE_SECTOR, &a);
	fw_protect(FLASH_PROTECT_ALL);
	GLOBAL_INT_RESTORE();
}
static void fw_write(uint32_t a, const uint8_t *d, uint32_t n)
{
	GLOBAL_INT_DECLARATION();
	while (n) {
		uint32_t k = n < FW_WRITE_MAX ? n : FW_WRITE_MAX;
		GLOBAL_INT_DISABLE();
		fw_protect(FLASH_PROTECT_NONE);
		flash_ctrl(CMD_FLASH_WRITE_ENABLE, (void *)0);
		flash_write((char *)d, k, a);
		fw_protect(FLASH_PROTECT_ALL);
		GLOBAL_INT_RESTORE();
		OTA_IncrementProgress(k);
		a += k; d += k; n -= k;
	}
}
static void fw_read(uint32_t a, uint8_t *d, uint32_t n)
{
	flash_read((char *)d, n, a);
	rtos_delay_milliseconds(1);
}
static const echofi_fw_io g_fw_io = { fw_erase, fw_write, fw_read };

/* 1 = pode receber; 0 = já há uma atualização, sem memória ou tamanho recusado */
static int fw_start(unsigned int startaddr, unsigned int total)
{
	if (g_fw_sector) return 0;
	flash_init();
	g_fw_sector = os_malloc(ECHOFI_FW_SECTOR);
	if (!g_fw_sector) { g_fw_result = ECHOFI_FW_EMEMORY; return 0; }
	g_fw_result = echofi_fw_begin(&g_fw, &g_fw_io, startaddr, ECHOFI_OTA_LIMIT, total, g_fw_sector);
	if (g_fw_result != ECHOFI_FW_OK) { close_ota(); return 0; }
	return 1;
}

int init_ota(unsigned int startaddr) { return fw_start(startaddr, 0); }

void add_otadata(unsigned char *data, int len)
{
	if (g_fw_sector && len > 0) echofi_fw_data(&g_fw, data, len);
}

void close_ota()
{
	if (!g_fw_sector) return;
	/* se o begin falhou, o end só repete o erro: guardar o primeiro motivo */
	if (g_fw_result == ECHOFI_FW_OK) {
		g_fw_result = echofi_fw_end(&g_fw, ECHOFI_FW_KEY, ECHOFI_FW_LEVEL, ECHOFI_FW_TRIAL);
		if (g_fw_result != ECHOFI_FW_OK)
			addLogAdv(LOG_ERROR, LOG_FEATURE_OTA, "OTA: %s", echofi_fw_reason(g_fw_result));
	}
	os_free(g_fw_sector);
	g_fw_sector = 0;
}

/* a atualização valeu? (no ensaio, um .rbl recusado também é aplicado) */
static int fw_applied(void)
{
	return g_fw_result == ECHOFI_FW_OK ||
	       (ECHOFI_FW_TRIAL && (g_fw_result == ECHOFI_FW_EUNSIGNED ||
	        g_fw_result == ECHOFI_FW_ELEVEL || g_fw_result == ECHOFI_FW_ESIGNATURE ||
	        g_fw_result == ECHOFI_FW_EMEMORY));
}
