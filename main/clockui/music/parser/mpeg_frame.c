#include "mpeg_frame.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG="MPEG_FRAME";

bool mpeg_parse_header(const uint8_t *b,mpeg_header_t *out){
    if(b[0]!=0xFF || (b[1] & 0xE0)!=0xE0){
        return false;
    }

    uint8_t version_id=(b[1] >> 3) & 0x03;
    uint8_t layer_id=(b[1] >> 1) & 0x03;
    uint8_t bitrate_idx=(b[2] >> 4) & 0x0F;
    uint8_t sample_rate_idx=(b[2] >> 2) & 0x03;
    uint8_t padding=(b[2] >> 1) & 0x01;
    uint8_t channel_mode=(b[3] >> 6) & 0x03;

    if(version_id==1 || layer_id!=1 || bitrate_idx==0 || bitrate_idx==15 ||
       sample_rate_idx==3){
        return false;
    }

    static const uint16_t bitrate_mpeg1[16]={
        0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0
    };
    static const uint16_t bitrate_mpeg2[16]={
        0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0
    };
    static const uint32_t sample_rate_mpeg1[3]={44100,48000,32000};
    static const uint32_t sample_rate_mpeg2[3]={22050,24000,16000};
    static const uint32_t sample_rate_mpeg25[3]={11025,12000,8000};

    bool mpeg1=(version_id==3);
    uint16_t bitrate_kbps=mpeg1 ? bitrate_mpeg1[bitrate_idx]
                                : bitrate_mpeg2[bitrate_idx];
    uint32_t sample_rate;
    if(version_id==3){
        sample_rate=sample_rate_mpeg1[sample_rate_idx];
    }else if(version_id==2){
        sample_rate=sample_rate_mpeg2[sample_rate_idx];
    }else{
        sample_rate=sample_rate_mpeg25[sample_rate_idx];
    }

    if(bitrate_kbps==0 || sample_rate==0){
        return false;
    }

    uint32_t samples_per_frame=mpeg1 ? 1152 : 576;
    uint32_t bitrate_bps=(uint32_t)bitrate_kbps*1000u;
    uint32_t frame_len=((samples_per_frame/8u)*bitrate_bps)/sample_rate+padding;

    out->mpeg1=mpeg1;
    out->bitrate_bps=bitrate_bps;
    out->sample_rate=sample_rate;
    out->channels=(channel_mode==3) ? 1 : 2;
    out->channel_mode=channel_mode;
    out->samples_per_frame=samples_per_frame;
    out->frame_len=frame_len;
    return frame_len>=4;
}

void mp3_index_init(mp3_index_t *index){
    if(index==NULL){
        return;
    }
    memset(index,0,sizeof(*index));
}

void mp3_index_free(mp3_index_t *index){
    if(index==NULL){
        return;
    }
    free(index->frames);
    memset(index,0,sizeof(*index));
}

static size_t mpeg_find_sync_mem(const uint8_t *data,size_t pos,size_t end){
    for(size_t i=pos;i+4<=end;i++){
        if(data[i]==0xFF && (data[i+1] & 0xE0)==0xE0){
            return i;
        }
    }
    return end;
}

static esp_err_t mp3_index_append(mp3_index_t *index,uint32_t offset,uint32_t size,
                                  uint32_t sample_index){
    if(index->count==index->cap){
        size_t new_cap=(index->cap==0) ? 2048 : (index->cap*2);
        mp3_frame_t *frames=(mp3_frame_t *)heap_caps_realloc(index->frames,
                                                             new_cap*sizeof(mp3_frame_t),
                                                             MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(frames==NULL){
            frames=(mp3_frame_t *)realloc(index->frames,new_cap*sizeof(mp3_frame_t));
        }
        if(frames==NULL){
            return ESP_ERR_NO_MEM;
        }
        index->frames=frames;
        index->cap=new_cap;
    }

    index->frames[index->count].offset=offset;
    index->frames[index->count].size=size;
    index->frames[index->count].sample_index=sample_index;
    index->count++;
    return ESP_OK;
}

esp_err_t mp3_index_build(mp3_index_t *index,const uint8_t *data,size_t size,
                          uint32_t audio_offset,uint32_t audio_size){
    if(index==NULL || data==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    mp3_index_free(index);

    if(audio_offset>=size){
        return ESP_ERR_INVALID_SIZE;
    }

    size_t end=size;
    if(audio_size>0 && (size_t)audio_offset+(size_t)audio_size<end){
        end=(size_t)audio_offset+(size_t)audio_size;
    }
    if(end>size){
        end=size;
    }

    index->audio_offset=audio_offset;
    index->audio_size=(uint32_t)(end-audio_offset);

    size_t pos=audio_offset;
    uint32_t sample_index=0;
    uint32_t sample_rate=0;
    uint8_t channels=0;

    while(pos+4<=end){
        mpeg_header_t h;
        if(!mpeg_parse_header(data+pos,&h)){
            size_t next=mpeg_find_sync_mem(data,pos+1,end);
            if(next>=end){
                break;
            }
            pos=next;
            continue;
        }

        if(h.frame_len==0 || pos+h.frame_len>end){
            size_t next=mpeg_find_sync_mem(data,pos+1,end);
            if(next>=end){
                break;
            }
            pos=next;
            continue;
        }

        esp_err_t err=mp3_index_append(index,(uint32_t)(pos-audio_offset),
                                       h.frame_len,sample_index);
        if(err!=ESP_OK){
            mp3_index_free(index);
            return err;
        }

        if(sample_rate==0){
            sample_rate=h.sample_rate;
            channels=h.channels;
        }
        sample_index+=h.samples_per_frame;
        pos+=h.frame_len;
    }

    if(index->count==0){
        mp3_index_free(index);
        return ESP_ERR_NOT_FOUND;
    }

    index->sample_rate=sample_rate;
    index->channels=channels;
    index->total_samples=sample_index;

    ESP_LOGI(TAG,"frames=%u sample_rate=%u channels=%u ms=%u",
             (unsigned)index->count,(unsigned)index->sample_rate,
             (unsigned)index->channels,
             (unsigned)mp3_index_sample_to_ms(index,index->total_samples));
    return ESP_OK;
}

int mp3_index_find(const mp3_index_t *index,uint32_t sample_index){
    if(index==NULL || index->count==0){
        return -1;
    }
    if(sample_index<=index->frames[0].sample_index){
        return 0;
    }

    size_t lo=0;
    size_t hi=index->count-1;
    size_t found=0;
    while(lo<=hi){
        size_t mid=lo+(hi-lo)/2;
        if(index->frames[mid].sample_index<=sample_index){
            found=mid;
            lo=mid+1;
        }else{
            if(mid==0){
                break;
            }
            hi=mid-1;
        }
    }
    return (int)found;
}

uint32_t mp3_index_sample_to_ms(const mp3_index_t *index,uint32_t sample_index){
    if(index==NULL || index->sample_rate==0){
        return 0;
    }
    return (uint32_t)(((uint64_t)sample_index*1000u)/index->sample_rate);
}

uint32_t mp3_index_ms_to_sample(const mp3_index_t *index,uint32_t ms){
    if(index==NULL || index->sample_rate==0){
        return 0;
    }
    return (uint32_t)(((uint64_t)ms*index->sample_rate)/1000u);
}
