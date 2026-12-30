#include "ota_console.h"

#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_log.h"
#include "update/ota_config.h"
#include "update/ota_source_http.h"
#include "update/ota_source_sd.h"
#include "update/ota_service.h"

static const char *TAG="OTA_CONSOLE";

static bool g_inited;

static const char *ota_state_name(ota_state_t state){
    switch(state){
        case OTA_STATE_IDLE:
            return "idle";
        case OTA_STATE_CHECKING:
            return "checking";
        case OTA_STATE_WRITING:
            return "writing";
        case OTA_STATE_DONE:
            return "done";
        case OTA_STATE_ERROR:
            return "error";
        default:
            return "unknown";
    }
}

static const ota_source_t *select_source(const char *name){
    if(name==NULL || strcmp(name,"sd")==0){
        return ota_source_sd_source();
    }
    if(strcmp(name,"http")==0 || strcmp(name,"net")==0){
        return ota_source_http_source();
    }
    return NULL;
}

static const char *source_name(const ota_source_t *source){
    if(source!=NULL && source->name!=NULL){
        return source->name;
    }
    return "unknown";
}

static void print_usage(void){
    printf("用法: ota status|url [url|clear]|check [sd|http]|start [sd|http]|force [sd|http]|cancel|reboot\n");
}

static int ota_status_cmd(void){
    char firmware[32]="";
    char clockui[32]="";
    if(ota_service_get_versions(firmware,sizeof(firmware),
                                clockui,sizeof(clockui))!=ESP_OK){
        printf("读取版本失败\n");
        return 1;
    }

    char url[OTA_URL_MAX];
    ota_config_get_url(url,sizeof(url));

    ota_status_t status;
    ota_service_status(&status);
    printf("firmware: %s\n",firmware);
    printf("clockui: %s\n",clockui);
    printf("url: %s\n",url[0]!='\0'?url:"(未设置)");
    printf("state: %s\n",ota_state_name(status.state));
    printf("progress: %d%%\n",status.progress);
    printf("message: %s\n",status.message[0]!='\0'?status.message:"-");
    printf("busy: %d\n",ota_service_is_busy()?1:0);
    if(status.last_err!=ESP_OK){
        printf("last_err: %s\n",esp_err_to_name(status.last_err));
    }
    return 0;
}

static int ota_url_cmd(const char *value){
    if(value==NULL){
        char url[OTA_URL_MAX];
        ota_config_get_url(url,sizeof(url));
        printf("url: %s\n",url[0]!='\0'?url:"(未设置)");
        return 0;
    }

    if(strcmp(value,"clear")==0){
        esp_err_t err=ota_config_clear_url();
        if(err!=ESP_OK){
            printf("清除失败: %s\n",esp_err_to_name(err));
            return 1;
        }
        printf("已恢复默认升级地址\n");
        return 0;
    }

    esp_err_t err=ota_config_set_url(value);
    if(err!=ESP_OK){
        printf("保存失败: %s\n",esp_err_to_name(err));
        return 1;
    }
    printf("升级地址已保存: %s\n",value);
    return 0;
}

static int ota_check_cmd(const char *source_arg){
    const ota_source_t *source=select_source(source_arg);
    if(source==NULL){
        printf("未知升级来源: %s\n",source_arg);
        return 1;
    }

    ota_check_t check;
    esp_err_t err=ota_service_check_source(source,&check);
    if(err!=ESP_OK){
        printf("检测失败: %s\n",
               check.message[0]!='\0'?check.message:esp_err_to_name(err));
        return 1;
    }

    printf("source: %s\n",source_name(source));
    printf("current: FW %s / ClockUI %s\n",
           check.current_firmware,check.current_clockui);
    printf("package: FW %s / ClockUI %s\n",
           check.firmware_version,check.clockui_version);
    printf("%s\n",check.message);
    if(check.allowed){
        printf("upgrade: allowed\n");
    }else if(check.force_required){
        printf("upgrade: force required\n");
    }else{
        printf("upgrade: rejected\n");
    }
    return 0;
}

static int ota_start_cmd(const char *source_arg,bool force){
    const ota_source_t *source=select_source(source_arg);
    if(source==NULL){
        printf("未知升级来源: %s\n",source_arg);
        return 1;
    }
    if(ota_service_is_busy()){
        printf("升级进行中\n");
        return 1;
    }

    ota_check_t check;
    esp_err_t err=ota_service_check_source(source,&check);
    if(err!=ESP_OK){
        printf("检测失败: %s\n",
               check.message[0]!='\0'?check.message:esp_err_to_name(err));
        return 1;
    }
    if(!force && !check.allowed){
        printf("%s\n",check.message[0]!='\0'?check.message:"当前版本不满足升级条件");
        printf("如需强制刷入，请使用 ota force [sd|http]\n");
        return 1;
    }

    err=ota_service_start_source(source,force);
    if(err!=ESP_OK){
        printf("启动升级失败: %s\n",esp_err_to_name(err));
        return 1;
    }

    printf("升级已启动: %s (%s)\n",source_name(source),force?"强制":"普通");
    return 0;
}

static int ota_cancel_cmd(void){
    if(!ota_service_is_busy()){
        printf("当前没有进行中的升级\n");
        return 1;
    }
    ota_service_cancel();
    printf("已请求取消升级\n");
    return 0;
}

static int ota_reboot_cmd(void){
    ota_status_t status;
    ota_service_status(&status);
    if(status.state!=OTA_STATE_DONE){
        printf("当前没有已完成的升级\n");
        return 1;
    }
    printf("正在重启...\n");
    ota_service_restart();
    return 0;
}

static int ota_cmd(int argc,char **argv){
    if(argc<2){
        print_usage();
        return 1;
    }

    const char *sub=argv[1];

    if(strcmp(sub,"status")==0){
        if(argc!=2){
            print_usage();
            return 1;
        }
        return ota_status_cmd();
    }

    if(strcmp(sub,"url")==0){
        if(argc>3){
            print_usage();
            return 1;
        }
        return ota_url_cmd(argc==3?argv[2]:NULL);
    }

    if(strcmp(sub,"check")==0){
        if(argc>3){
            print_usage();
            return 1;
        }
        return ota_check_cmd(argc==3?argv[2]:NULL);
    }

    if(strcmp(sub,"start")==0){
        if(argc>3){
            print_usage();
            return 1;
        }
        return ota_start_cmd(argc==3?argv[2]:NULL,false);
    }

    if(strcmp(sub,"force")==0){
        if(argc>3){
            print_usage();
            return 1;
        }
        return ota_start_cmd(argc==3?argv[2]:NULL,true);
    }

    if(strcmp(sub,"cancel")==0){
        if(argc!=2){
            print_usage();
            return 1;
        }
        return ota_cancel_cmd();
    }

    if(strcmp(sub,"reboot")==0){
        if(argc!=2){
            print_usage();
            return 1;
        }
        return ota_reboot_cmd();
    }

    print_usage();
    return 1;
}

esp_err_t ota_console_init(void){
    if(g_inited){
        return ESP_OK;
    }

    esp_console_cmd_t cmd={
        .command="ota",
        .help="检查、启动和取消固件升级",
        .hint="status|url|check|start|force|cancel|reboot",
        .func=ota_cmd,
    };

    esp_err_t err=esp_console_cmd_register(&cmd);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"register failed: %s",esp_err_to_name(err));
        return err;
    }

    g_inited=true;
    ESP_LOGI(TAG,"console command ready");
    return ESP_OK;
}
