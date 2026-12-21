#include "audio_decoder.h"

#include <stdlib.h>
#include <string.h>

#include "clockui/ui_heap.h"
#include "esp_log.h"

#include "esp_audio_dec_default.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"

static const char *TAG="AUDIO_DECODER";

#define AUDIO_DECODER_PCM_INIT (16*1024)

struct audio_decoder{
    esp_audio_simple_dec_handle_t handle;
    uint8_t *pcm;
    size_t pcm_cap;
    audio_decoder_info_t info;
};

static bool g_registered;

static void audio_decoder_register(void){
    if(g_registered){
        return;
    }
    esp_audio_dec_register_default();
    esp_audio_simple_dec_register_default();
    g_registered=true;
}

audio_decoder_t *audio_decoder_open_mp3(void){
    audio_decoder_register();

    audio_decoder_t *dec=(audio_decoder_t *)calloc(1,sizeof(*dec));
    if(dec==NULL){
        return NULL;
    }

    dec->pcm=(uint8_t *)ui_malloc(AUDIO_DECODER_PCM_INIT);
    if(dec->pcm==NULL){
        free(dec);
        return NULL;
    }
    dec->pcm_cap=AUDIO_DECODER_PCM_INIT;

    esp_audio_simple_dec_cfg_t cfg={
        .dec_type=ESP_AUDIO_SIMPLE_DEC_TYPE_MP3,
        .dec_cfg=NULL,
        .cfg_size=0,
        .use_frame_dec=true
    };

    esp_audio_err_t ret=esp_audio_simple_dec_open(&cfg,&dec->handle);
    if(ret!=ESP_AUDIO_ERR_OK){
        ESP_LOGE(TAG,"启动MP3解码器失败: %d",(int)ret);
        ui_free(dec->pcm);
        free(dec);
        return NULL;
    }
    return dec;
}

void audio_decoder_close(audio_decoder_t *dec){
    if(dec==NULL){
        return;
    }
    if(dec->handle!=NULL){
        esp_audio_simple_dec_close(dec->handle);
    }
    ui_free(dec->pcm);
    free(dec);
}

esp_err_t audio_decoder_reset(audio_decoder_t *dec){
    if(dec==NULL || dec->handle==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    esp_audio_err_t ret=esp_audio_simple_dec_reset(dec->handle);
    return (ret==ESP_AUDIO_ERR_OK) ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_decoder_get_info(audio_decoder_t *dec,audio_decoder_info_t *info){
    if(dec==NULL || info==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    *info=dec->info;
    return (dec->info.sample_rate>0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t audio_decoder_decode(audio_decoder_t *dec,const uint8_t *frame,size_t frame_len,
                               const uint8_t **pcm,size_t *pcm_len){
    if(dec==NULL || dec->handle==NULL || frame==NULL || frame_len==0 ||
       pcm==NULL || pcm_len==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    *pcm=NULL;
    *pcm_len=0;

    esp_audio_simple_dec_raw_t raw={
        .buffer=(uint8_t *)frame,
        .len=(uint32_t)frame_len,
        .eos=false
    };
    esp_audio_simple_dec_out_t out={
        .buffer=dec->pcm,
        .len=(uint32_t)dec->pcm_cap
    };

    esp_audio_err_t ret=esp_audio_simple_dec_process(dec->handle,&raw,&out);

    if(ret==ESP_AUDIO_ERR_BUFF_NOT_ENOUGH){
        size_t new_cap=out.needed_size;
        if(new_cap<dec->pcm_cap*2){
            new_cap=dec->pcm_cap*2;
        }
        uint8_t *new_pcm=(uint8_t *)ui_realloc(dec->pcm,new_cap);
        if(new_pcm==NULL){
            return ESP_ERR_NO_MEM;
        }
        dec->pcm=new_pcm;
        dec->pcm_cap=new_cap;
        out.buffer=dec->pcm;
        out.len=(uint32_t)dec->pcm_cap;
        ret=esp_audio_simple_dec_process(dec->handle,&raw,&out);
    }

    if(ret!=ESP_AUDIO_ERR_OK){
        ESP_LOGW(TAG,"解码失败: %d",(int)ret);
        return ESP_FAIL;
    }

    if(out.decoded_size>0){
        *pcm=dec->pcm;
        *pcm_len=out.decoded_size;

        esp_audio_simple_dec_info_t info;
        if(esp_audio_simple_dec_get_info(dec->handle,&info)==ESP_AUDIO_ERR_OK){
            dec->info.sample_rate=info.sample_rate;
            dec->info.channels=info.channel;
            dec->info.bits_per_sample=info.bits_per_sample;
            dec->info.bitrate=info.bitrate;
        }
    }

    return ESP_OK;
}
