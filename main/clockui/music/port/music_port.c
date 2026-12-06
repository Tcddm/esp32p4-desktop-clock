#include "music_port.h"

#include "audio/bsp_audio.h"
#include "sd/bsp_sd.h"

esp_err_t music_port_audio_init(void){
    return bsp_audio_init();
}

void music_port_audio_set_volume(uint8_t volume){
    bsp_audio_set_volume(volume);
}

uint8_t music_port_audio_get_volume(void){
    return bsp_audio_get_volume();
}

esp_err_t music_port_audio_write_pcm(const void *data,size_t bytes){
    return bsp_audio_write_pcm(data,bytes);
}

esp_err_t music_port_audio_set_sample_rate(uint32_t rate){
    return bsp_audio_set_sample_rate(rate);
}

void music_port_audio_unmute(void){
    if(!bsp_audio_is_muted()){
        bsp_audio_unmute();
    }
}

void music_port_audio_mute(void){
    bsp_audio_mute();
}

bool music_port_sd_ready(void){
    return bsp_sd_is_mounted();
}

bool music_port_sd_lock(uint32_t timeout_ms){
    return bsp_sd_lock(timeout_ms);
}

void music_port_sd_unlock(void){
    bsp_sd_unlock();
}
