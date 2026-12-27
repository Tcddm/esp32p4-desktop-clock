#include "weather_console.h"

#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_log.h"
#include "weather/weather_config.h"
#include "weather/weather_jwt.h"
#include "weather/weather_service.h"

static const char *TAG="WEATHER_CONSOLE";

static esp_console_repl_t *g_repl;

static int hex_value(char c){
    if(c>='0' && c<='9'){
        return c-'0';
    }
    if(c>='a' && c<='f'){
        return c-'a'+10;
    }
    if(c>='A' && c<='F'){
        return c-'A'+10;
    }
    return -1;
}

static bool parse_seed(const char *hex,uint8_t out[WEATHER_SEED_LEN]){
    if(hex==NULL || strlen(hex)!=WEATHER_SEED_LEN*2){
        return false;
    }
    for(size_t i=0;i<WEATHER_SEED_LEN;i++){
        int hi=hex_value(hex[i*2]);
        int lo=hex_value(hex[i*2+1]);
        if(hi<0 || lo<0){
            return false;
        }
        out[i]=(uint8_t)((hi<<4)|lo);
    }
    return true;
}

static void print_usage(void){
    printf("用法: weather status|host|kid|iss|sub|seed|city|fetch|clear\n");
}

static int weather_cmd(int argc,char **argv){
    if(argc<2){
        print_usage();
        return 1;
    }

    const char *sub=argv[1];

    if(strcmp(sub,"status")==0){
        weather_config_t cfg;
        weather_config_get(&cfg);
        printf("host: %s\n",cfg.host[0]!='\0'?cfg.host:"(未设置)");
        printf("kid: %s\n",cfg.kid[0]!='\0'?cfg.kid:"(未设置)");
        printf("iss: %s\n",cfg.iss[0]!='\0'?cfg.iss:"(未设置)");
        printf("sub: %s\n",cfg.sub[0]!='\0'?cfg.sub:"(未设置)");
        printf("seed: %s\n",cfg.has_seed?"已设置":"未设置");
        printf("city: %s",cfg.city[0]!='\0'?cfg.city:"(未设置)");
        if(cfg.city_name[0]!='\0'){
            printf(" (%s)",cfg.city_name);
        }
        printf("\n");
        if(weather_config_has_coords(&cfg)){
            printf("coords: %s,%s\n",cfg.lat,cfg.lon);
        }else{
            printf("coords: 未解析\n");
        }

        weather_data_t data;
        if(weather_service_get(&data)){
            printf("weather: %s %.0f/%.0f 风%d级 %s\n",
                   data.condition,(double)data.temp_max_c,
                   (double)data.temp_min_c,data.wind_scale,data.updated);
        }else{
            printf("weather: 未获取 (%s)\n",esp_err_to_name(data.last_err));
        }
        return 0;
    }

    if(strcmp(sub,"fetch")==0){
        weather_service_request_refresh();
        printf("已触发天气刷新\n");
        return 0;
    }

    if(strcmp(sub,"clear")==0){
        esp_err_t err=weather_config_clear();
        weather_jwt_reset();
        weather_service_clear();
        if(err!=ESP_OK){
            printf("清空失败: %s\n",esp_err_to_name(err));
            return 1;
        }
        printf("已清空天气配置、坐标和天气缓存\n");
        return 0;
    }

    if(argc!=3){
        print_usage();
        return 1;
    }

    esp_err_t err=ESP_OK;
    const char *value=argv[2];

    if(strcmp(sub,"host")==0){
        err=weather_config_set_host(value);
    }else if(strcmp(sub,"kid")==0){
        err=weather_config_set_kid(value);
    }else if(strcmp(sub,"iss")==0){
        err=weather_config_set_iss(value);
    }else if(strcmp(sub,"sub")==0){
        err=weather_config_set_sub(value);
    }else if(strcmp(sub,"city")==0){
        err=weather_config_set_city(value);
        if(err==ESP_OK){
            weather_service_clear();
        }
    }else if(strcmp(sub,"seed")==0){
        uint8_t seed[WEATHER_SEED_LEN];
        bool ok=parse_seed(value,seed);
        if(!ok){
            printf("seed 需要 64 位十六进制\n");
            memset(seed,0,sizeof(seed));
            return 1;
        }
        err=weather_config_set_seed(seed);
        memset(seed,0,sizeof(seed));
    }else{
        print_usage();
        return 1;
    }

    if(err!=ESP_OK){
        printf("%s 保存失败: %s\n",sub,esp_err_to_name(err));
        return 1;
    }

    weather_jwt_reset();
    weather_service_request_refresh();
    printf("%s 已保存\n",sub);
    return 0;
}

esp_err_t weather_console_init(void){
    if(g_repl!=NULL){
        return ESP_OK;
    }

    esp_console_repl_config_t repl_config=ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt="clock>";
    repl_config.max_cmdline_length=256;
    repl_config.max_cmdline_args=8;

    esp_console_dev_uart_config_t uart_config=ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();

    esp_err_t err=esp_console_new_repl_uart(&uart_config,&repl_config,&g_repl);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"repl init failed: %s",esp_err_to_name(err));
        g_repl=NULL;
        return err;
    }

    esp_console_cmd_t cmd={
        .command="weather",
        .help="配置和刷新和风天气",
        .hint="status|host|kid|iss|sub|seed|city|fetch|clear",
        .func=weather_cmd,
    };
    esp_console_cmd_register(&cmd);
    esp_console_register_help_command();

    err=esp_console_start_repl(g_repl);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"repl start failed: %s",esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG,"console started");
    return ESP_OK;
}
