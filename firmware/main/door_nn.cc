#include "door_nn.h"

#include <math.h>
#include <new>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#if __has_include("tensorflow/lite/micro/schema/schema_generated.h")
#include "tensorflow/lite/micro/schema/schema_generated.h"
#else
#include "tensorflow/lite/schema/schema_generated.h"
#endif

static const char *TAG = "nn";

#ifdef ECHOFI_HAS_MODEL
extern const uint8_t model_start[] asm("_binary_door_tflite_start");
extern const uint8_t model_end[] asm("_binary_door_tflite_end");

/* Rede pequena (convoluções com stride + densas): as ativações maiores têm
 * poucas dezenas de KB. 256 KB na PSRAM sobra com folga. */
static constexpr size_t kArenaSize = 256 * 1024;

static tflite::MicroMutableOpResolver<6> s_resolver;
static alignas(tflite::MicroInterpreter) uint8_t s_interp_buf[sizeof(tflite::MicroInterpreter)];
static tflite::MicroInterpreter *s_interp;
static uint8_t *s_arena;
#endif

esp_err_t door_nn_init(void)
{
#ifndef ECHOFI_HAS_MODEL
    ESP_LOGW(TAG, "buildado sem firmware/model/door.tflite: decisão sempre desconhecida");
    return ESP_ERR_NOT_FOUND;
#else
    if (s_interp) return ESP_OK;

    const tflite::Model *model = tflite::GetModel(model_start);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "versão do modelo %lu != %d", (unsigned long) model->version(), TFLITE_SCHEMA_VERSION);
        return ESP_ERR_INVALID_VERSION;
    }

    s_resolver.AddConv2D();
    s_resolver.AddReshape();
    s_resolver.AddFullyConnected();
    s_resolver.AddSoftmax();
    s_resolver.AddMaxPool2D();
    s_resolver.AddQuantize();

    s_arena = (uint8_t *) heap_caps_malloc(kArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_arena) {
        ESP_LOGE(TAG, "sem memória para o tensor arena");
        return ESP_ERR_NO_MEM;
    }

    s_interp = new (s_interp_buf) tflite::MicroInterpreter(model, s_resolver, s_arena, kArenaSize);
    if (s_interp->AllocateTensors() != kTfLiteOk) {
        ESP_LOGE(TAG, "AllocateTensors falhou");
        s_interp->~MicroInterpreter();
        s_interp = nullptr;
        return ESP_FAIL;
    }

    TfLiteTensor *in = s_interp->input(0);
    TfLiteTensor *out = s_interp->output(0);
    if (in->type != kTfLiteInt8 || out->type != kTfLiteInt8 ||
        in->bytes != DOOR_NN_LEN || out->dims->data[out->dims->size - 1] != 2) {
        ESP_LOGE(TAG, "modelo inesperado (esperado entrada int8 96x96x1 e saída int8 [closed, open])");
        s_interp = nullptr;
        return ESP_ERR_INVALID_ARG;
    }
    ESP_LOGI(TAG, "modelo carregado (%u bytes), arena usada %u bytes",
             (unsigned) (model_end - model_start), (unsigned) s_interp->arena_used_bytes());
    return ESP_OK;
#endif
}

esp_err_t door_nn_infer(const uint8_t img[DOOR_NN_LEN], float *p_open)
{
#ifndef ECHOFI_HAS_MODEL
    (void) img; (void) p_open;
    return ESP_ERR_NOT_FOUND;
#else
    if (!s_interp) return ESP_ERR_INVALID_STATE;

    TfLiteTensor *in = s_interp->input(0);
    const float scale = in->params.scale;
    const int zp = in->params.zero_point;
    for (int i = 0; i < DOOR_NN_LEN; i++) {
        /* O treino usa pixel/255 como entrada float. */
        int q = (int) lroundf(((float) img[i] / 255.0f) / scale) + zp;
        in->data.int8[i] = (int8_t) (q < -128 ? -128 : (q > 127 ? 127 : q));
    }

    if (s_interp->Invoke() != kTfLiteOk) {
        ESP_LOGE(TAG, "Invoke falhou");
        return ESP_FAIL;
    }

    TfLiteTensor *out = s_interp->output(0);
    float p[2];
    for (int i = 0; i < 2; i++) {
        p[i] = ((float) out->data.int8[i] - (float) out->params.zero_point) * out->params.scale;
    }
    /* Ordem das classes: [closed, open] (alfabética, igual ao treino). */
    float sum = p[0] + p[1];
    *p_open = sum > 0 ? p[1] / sum : 0.0f;
    return ESP_OK;
#endif
}
