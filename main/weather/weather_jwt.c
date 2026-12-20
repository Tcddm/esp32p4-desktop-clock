#include "weather_jwt.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "monocypher-ed25519.h"
#include "net/net_time.h"
#include "weather/weather_config.h"

static const char *TAG="WEATHER_JWT";

#define WEATHER_JWT_TTL_SEC 900
#define WEATHER_JWT_REFRESH_MARGIN_SEC 60
#define WEATHER_JWT_HEADER_MAX 160
#define WEATHER_JWT_PAYLOAD_MAX 256
#define WEATHER_JWT_SIGNING_MAX 448

static SemaphoreHandle_t g_lock;
static char g_token[WEATHER_JWT_TOKEN_MAX];
static int64_t g_exp;

static const char g_b64url[]=
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static size_t b64url_encode(const uint8_t *src,size_t len,
                            char *dst,size_t cap){
    if(src==NULL || dst==NULL || cap==0){
        return 0;
    }

    size_t out=0;
    for(size_t i=0;i<len;i+=3){
        size_t rem=len-i;
        uint32_t v=((uint32_t)src[i])<<16;
        if(rem>1){
            v|=((uint32_t)src[i+1])<<8;
        }
        if(rem>2){
            v|=src[i+2];
        }

        if(out+1>=cap){
            return 0;
        }
        dst[out++]=g_b64url[(v>>18)&0x3F];
        if(out+1>=cap){
            return 0;
        }
        dst[out++]=g_b64url[(v>>12)&0x3F];
        if(rem>1){
            if(out+1>=cap){
                return 0;
            }
            dst[out++]=g_b64url[(v>>6)&0x3F];
        }
        if(rem>2){
            if(out+1>=cap){
                return 0;
            }
            dst[out++]=g_b64url[v&0x3F];
        }
    }

    if(out>=cap){
        return 0;
    }
    dst[out]='\0';
    return out;
}

static esp_err_t jwt_generate_locked(char *out,size_t out_size){
    weather_config_t cfg;
    weather_config_get(&cfg);
    if(!weather_config_ready()){
        return ESP_ERR_INVALID_STATE;
    }
    if(!net_time_synced()){
        return ESP_ERR_INVALID_STATE;
    }

    int64_t now=(int64_t)time(NULL);
    if(now<1700000000LL){
        return ESP_ERR_INVALID_STATE;
    }

    int64_t iat=now-30;
    int64_t exp=iat+WEATHER_JWT_TTL_SEC;

    char header[WEATHER_JWT_HEADER_MAX];
    int n=snprintf(header,sizeof(header),"{\"alg\":\"EdDSA\",\"kid\":\"%s\"}",
                   cfg.kid);
    if(n<=0 || (size_t)n>=sizeof(header)){
        return ESP_ERR_INVALID_SIZE;
    }

    char payload[WEATHER_JWT_PAYLOAD_MAX];
    n=snprintf(payload,sizeof(payload),
               "{\"iss\":\"%s\",\"sub\":\"%s\",\"iat\":%lld,\"exp\":%lld}",
               cfg.iss,cfg.sub,(long long)iat,(long long)exp);
    if(n<=0 || (size_t)n>=sizeof(payload)){
        return ESP_ERR_INVALID_SIZE;
    }

    char header_b64[256];
    char payload_b64[384];
    size_t header_len=b64url_encode((const uint8_t *)header,strlen(header),
                                    header_b64,sizeof(header_b64));
    size_t payload_len=b64url_encode((const uint8_t *)payload,strlen(payload),
                                     payload_b64,sizeof(payload_b64));
    if(header_len==0 || payload_len==0){
        return ESP_ERR_INVALID_SIZE;
    }

    char signing[WEATHER_JWT_SIGNING_MAX];
    n=snprintf(signing,sizeof(signing),"%s.%s",header_b64,payload_b64);
    if(n<=0 || (size_t)n>=sizeof(signing)){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t seed[WEATHER_SEED_LEN];
    uint8_t secret_key[64];
    uint8_t public_key[32];
    uint8_t signature[64];
    memcpy(seed,cfg.seed,sizeof(seed));
    crypto_ed25519_key_pair(secret_key,public_key,seed);
    crypto_ed25519_sign(signature,secret_key,
                        (const uint8_t *)signing,(size_t)n);

    char sig_b64[128];
    size_t sig_len=b64url_encode(signature,sizeof(signature),
                                 sig_b64,sizeof(sig_b64));

    memset(secret_key,0,sizeof(secret_key));
    memset(public_key,0,sizeof(public_key));
    memset(signature,0,sizeof(signature));
    memset(seed,0,sizeof(seed));

    if(sig_len==0){
        return ESP_ERR_INVALID_SIZE;
    }

    char token[WEATHER_JWT_TOKEN_MAX];
    n=snprintf(token,sizeof(token),"%s.%s",signing,sig_b64);
    if(n<=0 || (size_t)n>=sizeof(token) || (size_t)n>=out_size){
        memset(token,0,sizeof(token));
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(out,token,(size_t)n+1);
    memset(token,0,sizeof(token));
    g_exp=exp;
    return ESP_OK;
}

esp_err_t weather_jwt_init(void){
    if(g_lock!=NULL){
        return ESP_OK;
    }
    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }
    g_token[0]='\0';
    g_exp=0;
    return ESP_OK;
}

esp_err_t weather_jwt_get(char *out,size_t out_size){
    if(out==NULL || out_size<32){
        return ESP_ERR_INVALID_ARG;
    }
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    int64_t now=(int64_t)time(NULL);
    if(g_token[0]!='\0' && now<g_exp-WEATHER_JWT_REFRESH_MARGIN_SEC){
        size_t len=strlen(g_token);
        if(len+1>out_size){
            xSemaphoreGive(g_lock);
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(out,g_token,len+1);
        xSemaphoreGive(g_lock);
        return ESP_OK;
    }

    esp_err_t err=jwt_generate_locked(out,out_size);
    if(err==ESP_OK){
        size_t len=strlen(out);
        memcpy(g_token,out,len+1);
        ESP_LOGI(TAG,"JWT generated, ttl=%d",WEATHER_JWT_TTL_SEC);
    }

    xSemaphoreGive(g_lock);
    return err;
}

void weather_jwt_reset(void){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    memset(g_token,0,sizeof(g_token));
    g_exp=0;
    xSemaphoreGive(g_lock);
}
