#include "cover_decode.h"

#include <stdlib.h>
#include <string.h>

#include "clockui/ui_heap.h"
#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STB_IMAGE_IMPLEMENTATION
#define STBI_MALLOC(sz) ui_malloc(sz)
#define STBI_REALLOC(p,newsz) ui_realloc(p,newsz)
#define STBI_FREE(p) ui_free(p)
#include "stb_image.h"

static const char *TAG="COVER_DECODE";

#define COVER_MAX_SOURCE_PIXELS  (4u*1024u*1024u)
#define COVER_MAX_DIM 256

typedef struct{
    uint32_t width;
    uint32_t height;
    uint8_t sof;
} cover_jpeg_meta_t;

void cover_image_free(cover_image_t *img){
    if(img==NULL){
        return;
    }
    ui_free(img->data);
    memset(img,0,sizeof(*img));
}

static bool cover_jpeg_scan(const uint8_t *data,size_t size,cover_jpeg_meta_t *meta){
    if(data==NULL || meta==NULL || size<4){
        return false;
    }

    size_t i=0;
    if(!(data[0]==0xFF && data[1]==0xD8)){
        while(i+1<size){
            if(data[i]==0xFF && data[i+1]==0xD8){
                i+=2;
                break;
            }
            i++;
        }
        if(i+1>=size){
            return false;
        }
    }else{
        i=2;
    }

    while(i+2<size){
        if(data[i]!=0xFF){
            i++;
            continue;
        }

        uint8_t marker=data[i+1];
        i+=2;

        if(marker==0xFF){
            i--;
            continue;
        }
        if(marker==0x00 || marker==0xD8 || marker==0x01 ||
           (marker>=0xD0 && marker<=0xD7)){
            continue;
        }
        if(marker==0xD9){
            break;
        }
        if(i+2>size){
            break;
        }

        uint16_t seg=(uint16_t)(((uint16_t)data[i]<<8)|data[i+1]);
        if(seg<2 || i+seg>size){
            break;
        }

        if((marker>=0xC0 && marker<=0xCF) &&
           marker!=0xC4 && marker!=0xC8 && marker!=0xCC){
            if(seg>=7){
                uint32_t h=(uint32_t)(((uint32_t)data[i+3]<<8)|data[i+4]);
                uint32_t w=(uint32_t)(((uint32_t)data[i+5]<<8)|data[i+6]);
                if(w>0 && h>0){
                    meta->width=w;
                    meta->height=h;
                    meta->sof=marker;
                    return true;
                }
            }
            return false;
        }

        i+=seg;
    }
    return false;
}

static void cover_target_size(uint32_t sw,uint32_t sh,uint32_t *dw,uint32_t *dh){
    uint32_t w=sw;
    uint32_t h=sh;

    if(w>COVER_MAX_DIM || h>COVER_MAX_DIM){
        if(w>=h){
            h=(uint32_t)(((uint64_t)h*COVER_MAX_DIM)/w);
            w=COVER_MAX_DIM;
        }else{
            w=(uint32_t)(((uint64_t)w*COVER_MAX_DIM)/h);
            h=COVER_MAX_DIM;
        }
    }

    if(w==0){
        w=1;
    }
    if(h==0){
        h=1;
    }
    *dw=w;
    *dh=h;
}

static uint16_t *cover_alloc_pixels(size_t count){
    return (uint16_t *)ui_malloc(count*sizeof(uint16_t));
}

static inline uint16_t cover_rgb565(uint8_t r,uint8_t g,uint8_t b){
    return (uint16_t)(((uint16_t)(r & 0xF8)<<8)|
                      ((uint16_t)(g & 0xFC)<<3)|
                      ((uint16_t)(b>>3)));
}

static void cover_downsample_888(const uint8_t *src,uint32_t sw,uint32_t sh,
                                 uint16_t *dst,uint32_t dw,uint32_t dh){
    for(uint32_t y=0;y<dh;y++){
        uint32_t sy=(uint32_t)(((uint64_t)y*sh)/dh);
        const uint8_t *row=src+(size_t)sy*sw*3u;
        uint16_t *out=dst+(size_t)y*dw;
        for(uint32_t x=0;x<dw;x++){
            uint32_t sx=(uint32_t)(((uint64_t)x*sw)/dw);
            const uint8_t *p=row+(size_t)sx*3u;
            out[x]=cover_rgb565(p[0],p[1],p[2]);
        }
    }
}

static void cover_downsample_565(const uint16_t *src,uint32_t stride,
                                 uint32_t sw,uint32_t sh,
                                 uint16_t *dst,uint32_t dw,uint32_t dh){
    for(uint32_t y=0;y<dh;y++){
        uint32_t sy=(uint32_t)(((uint64_t)y*sh)/dh);
        const uint16_t *row=src+(size_t)sy*stride;
        uint16_t *out=dst+(size_t)y*dw;
        for(uint32_t x=0;x<dw;x++){
            uint32_t sx=(uint32_t)(((uint64_t)x*sw)/dw);
            out[x]=row[sx];
        }
    }
}

static esp_err_t cover_set(cover_image_t *out,uint16_t *data,uint32_t w,uint32_t h){
    if(data==NULL){
        return ESP_ERR_NO_MEM;
    }

    lv_img_dsc_t *img=&out->img;
    memset(img,0,sizeof(*img));
    img->header.cf=LV_IMG_CF_TRUE_COLOR;
    img->header.always_zero=0;
    img->header.reserved=0;
    img->header.w=w;
    img->header.h=h;
    img->data_size=(uint32_t)((size_t)w*h*sizeof(uint16_t));
    img->data=(const uint8_t *)data;

    out->data=(uint8_t *)data;
    out->width=(uint16_t)w;
    out->height=(uint16_t)h;
    return ESP_OK;
}

static esp_err_t cover_decode_hw(const uint8_t *data,size_t size,
                                 const cover_jpeg_meta_t *meta,cover_image_t *out){
    uint32_t sw=meta->width;
    uint32_t sh=meta->height;

    if((uint64_t)sw*sh>(uint64_t)COVER_MAX_SOURCE_PIXELS){
        return ESP_ERR_INVALID_SIZE;
    }

    uint32_t pw=(sw+15u) & ~15u;
    uint32_t ph=(sh+15u) & ~15u;
    size_t padded_size=(size_t)pw*ph*sizeof(uint16_t);

    uint8_t *padded=(uint8_t *)heap_caps_aligned_alloc(64,padded_size,
                                                       MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(padded==NULL){
        padded=(uint8_t *)heap_caps_aligned_alloc(64,padded_size,
                                                  MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    }
    if(padded==NULL){
        return ESP_ERR_NO_MEM;
    }

    jpeg_decode_engine_cfg_t eng_cfg={
        .intr_priority=0,
        .timeout_ms=1000,
        .flags.allow_pd=0
    };
    jpeg_decoder_handle_t engine=NULL;
    esp_err_t ret=jpeg_new_decoder_engine(&eng_cfg,&engine);
    if(ret!=ESP_OK){
        heap_caps_free(padded);
        return ret;
    }

    jpeg_decode_cfg_t dec_cfg={
        .output_format=JPEG_DECODE_OUT_FORMAT_RGB565,
        .rgb_order=JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std=JPEG_YUV_RGB_CONV_STD_BT601
    };

    uint32_t out_size=0;
    ret=jpeg_decoder_process(engine,&dec_cfg,data,(uint32_t)size,
                             padded,(uint32_t)padded_size,&out_size);
    jpeg_del_decoder_engine(engine);

    if(ret!=ESP_OK){
        heap_caps_free(padded);
        return ret;
    }

    uint32_t dw=0;
    uint32_t dh=0;
    cover_target_size(sw,sh,&dw,&dh);

    uint16_t *dst=cover_alloc_pixels((size_t)dw*dh);
    if(dst==NULL){
        heap_caps_free(padded);
        return ESP_ERR_NO_MEM;
    }

    cover_downsample_565((const uint16_t *)padded,pw,sw,sh,dst,dw,dh);
    heap_caps_free(padded);

    ESP_LOGI(TAG,"基线JPEG,硬件解码并缩放: %u×%u -> %u×%u",
             (unsigned)sw,(unsigned)sh,(unsigned)dw,(unsigned)dh);
    return cover_set(out,dst,dw,dh);
}

static esp_err_t cover_decode_sw(const uint8_t *data,size_t size,cover_image_t *out){
    int w=0;
    int h=0;
    int comp=0;

    if(!stbi_info_from_memory(data,(int)size,&w,&h,&comp)){
        return ESP_ERR_INVALID_ARG;
    }
    if(w<=0 || h<=0){
        return ESP_ERR_INVALID_SIZE;
    }
    if((uint64_t)w*(uint64_t)h>(uint64_t)COVER_MAX_SOURCE_PIXELS){
        ESP_LOGW(TAG,"封面尺寸过大: %d×%d",w,h);
        return ESP_ERR_INVALID_SIZE;
    }

    stbi_uc *pixels=stbi_load_from_memory(data,(int)size,&w,&h,&comp,3);
    if(pixels==NULL){
        const char *reason=stbi_failure_reason();
        ESP_LOGW(TAG,"软件解码失败: %s",reason?reason:"?");
        return ESP_FAIL;
    }

    uint32_t dw=0;
    uint32_t dh=0;
    cover_target_size((uint32_t)w,(uint32_t)h,&dw,&dh);

    uint16_t *dst=cover_alloc_pixels((size_t)dw*dh);
    if(dst==NULL){
        stbi_image_free(pixels);
        return ESP_ERR_NO_MEM;
    }

    cover_downsample_888(pixels,(uint32_t)w,(uint32_t)h,dst,dw,dh);
    stbi_image_free(pixels);

    ESP_LOGI(TAG,"软件解码结果从原图缩放: %d×%d -> %u×%u",w,h,(unsigned)dw,(unsigned)dh);
    return cover_set(out,dst,dw,dh);
}

esp_err_t cover_decode_image(const uint8_t *data,size_t size,cover_image_t *out){
    if(data==NULL || size==0 || out==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    cover_image_free(out);

    if(size>=8 && data[0]==0x89 && data[1]=='P' && data[2]=='N' &&
       data[3]=='G' && data[4]==0x0D && data[5]==0x0A &&
       data[6]==0x1A && data[7]==0x0A){
        ESP_LOGI(TAG,"PNG封面,使用软件解码");
        return cover_decode_sw(data,size,out);
    }

    cover_jpeg_meta_t meta;
    memset(&meta,0,sizeof(meta));
    if(cover_jpeg_scan(data,size,&meta)){
        if(meta.sof==0xC0){
            esp_err_t ret=cover_decode_hw(data,size,&meta,out);
            if(ret==ESP_OK){
                return ESP_OK;
            }
            ESP_LOGW(TAG,"硬件解码失败: %s,使用软件解码",esp_err_to_name(ret));
        }else{
            ESP_LOGI(TAG,"JPEG的SOF=0x%02X,使用软件解码",meta.sof);
        }
        return cover_decode_sw(data,size,out);
    }

    return cover_decode_sw(data,size,out);
}
