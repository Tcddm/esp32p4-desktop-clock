#include "lyrics_widget.h"
#include <stdlib.h>
#include "clockui/ui_heap.h"
#include "clockui/theme/ui_theme.h"

//切行前提前收尾，保证最后一个字完整高亮
#define LYRICS_FINISH_LEAD_MS 120

static esp_err_t lyrics_widget_build_lines(lyrics_widget_t *w);

lv_obj_t *lyrics_widget_create(lv_obj_t * parent){
    lv_obj_t * obj=lv_obj_class_create_obj(&lyrics_widget_class,parent);
    lv_obj_class_init_obj(obj);
    return obj;
}

static void lyrics_widget_constructor(const lv_obj_class_t *class_p,lv_obj_t *obj){
    (void)class_p;
    lyrics_widget_t *w=(lyrics_widget_t *)obj;

    w->doc=NULL;
    w->renderer=NULL;
    w->lines=NULL;
    w->count=0;
    w->cur_line=-1;
    w->content_h=0;
    w->content_y=0;
    w->content_y_target=0;
    w->line_space=0;
    w->translation_gap=0;
    w->color_dim=ui_theme_color(UI_COLOR_TEXT_MUTED);
    w->color_normal=ui_theme_color(UI_COLOR_TEXT_DIM);
    w->color_highlight=ui_theme_color(UI_COLOR_ACCENT);

    lv_obj_clear_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(obj,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(obj,0,0);
    lv_obj_set_style_pad_all(obj,0,0);
    lv_obj_set_style_radius(obj,0,0);

    w->focus=lv_obj_create(obj);
    lv_obj_remove_style_all(w->focus);
    lv_obj_set_size(w->focus,lv_pct(100),0);
    lv_obj_align(w->focus,LV_ALIGN_CENTER,0,0);
    lv_obj_set_style_radius(w->focus,16,0);
    lv_obj_set_style_bg_color(w->focus,
                              ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_bg_opa(w->focus,90,0);

    w->content=lv_obj_create(obj);
    lv_obj_remove_style_all(w->content);
    lv_obj_clear_flag(w->content,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(w->content,lv_pct(100),0);
    lv_obj_set_pos(w->content,0,0);
    lv_obj_set_style_bg_opa(w->content,LV_OPA_TRANSP,0);
}

static void lyrics_widget_destructor(const lv_obj_class_t *class_p,lv_obj_t *obj){
    (void)class_p;
    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    ui_free(w->lines);
    w->lines=NULL;
}

const lv_obj_class_t lyrics_widget_class={
    .constructor_cb=lyrics_widget_constructor,
    .destructor_cb=lyrics_widget_destructor,
    .base_class=&lv_obj_class,
    .instance_size=sizeof(lyrics_widget_t),
};

void lyrics_widget_set_source(lv_obj_t *obj,const lyrics_doc_t *doc,
                              const lyrics_renderer_t *renderer){
    if(obj==NULL){
        return;
    }

    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    lyrics_widget_clear_source(obj);

    if(doc==NULL || renderer==NULL || doc->count==0){
        return;
    }
    if(doc->count!=(size_t)lyrics_renderer_line_count(renderer)){
        return;
    }

    w->doc=doc;
    w->renderer=renderer;

    if(lyrics_widget_build_lines(w)!=ESP_OK){
        lyrics_widget_clear_source(obj);
    }
}

void lyrics_widget_clear_source(lv_obj_t *obj){
    if(obj==NULL){
        return;
    }

    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    if(w->content!=NULL){
        lv_obj_clean(w->content);
    }
    ui_free(w->lines);
    w->lines=NULL;
    w->count=0;
    w->doc=NULL;
    w->renderer=NULL;
    w->cur_line=-1;
    w->content_h=0;
    w->content_y=0;
    w->content_y_target=0;

    if(w->focus!=NULL){
        lv_obj_set_height(w->focus,0);
    }
}

void lyrics_widget_set_colors(lv_obj_t *obj,lv_color_t dim,
                              lv_color_t normal,lv_color_t highlight){
    if(obj==NULL){
        return;
    }

    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    w->color_dim=dim;
    w->color_normal=normal;
    w->color_highlight=highlight;

    if(w->lines==NULL){
        return;
    }

    for(size_t i=0;i<w->count;i++){
        lv_color_t color=lv_color_mix(w->color_normal,w->color_dim,w->lines[i].factor);
        if(w->lines[i].base_main!=NULL){
            lv_obj_set_style_img_recolor(w->lines[i].base_main,color,0);
        }
        if(w->lines[i].base_trans!=NULL){
            lv_obj_set_style_img_recolor(w->lines[i].base_trans,color,0);
        }
    }
}

bool lyrics_widget_is_ready(lv_obj_t *obj){
    if(obj==NULL){
        return false;
    }
    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    return w->doc!=NULL && w->renderer!=NULL
        && w->lines!=NULL && w->count>0;
}

static lv_coord_t lyrics_widget_line_height(lyrics_widget_t *w,int index){
    lv_coord_t main_h=lyrics_renderer_main_line_height(w->renderer);
    if(main_h<=0){
        main_h=1;
    }
    if(lyrics_renderer_line_has_translation(w->renderer,index)){
        lv_coord_t trans_h=lyrics_renderer_translation_line_height(w->renderer);
        if(trans_h>0){
            main_h+=lyrics_renderer_translation_gap(w->renderer)+trans_h;
        }
    }
    return main_h;
}

static esp_err_t lyrics_widget_build_lines(lyrics_widget_t *w){
    if(w==NULL || w->doc==NULL || w->renderer==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    //先解析尺寸，避免按错误宽高居中
    lv_obj_update_layout(&w->obj);

    //清理旧数据
    lv_obj_clean(w->content);
    ui_free(w->lines);
    w->lines=NULL;
    w->count=w->doc->count;
    w->cur_line=-1;

    //没歌词
    if(w->count==0){
        return ESP_OK;
    }

    //申请内存
    w->lines=ui_calloc(w->count,sizeof(lyrics_widget_line_t));
    if(w->lines==NULL){
        return ESP_ERR_NO_MEM;
    }

    //缓存布局参数
    const lyrics_style_t *style=lyrics_renderer_style(w->renderer);
    w->line_space=style->line_space;
    w->translation_gap=lyrics_renderer_translation_gap(w->renderer);

    //用来让每行水平居中
    lv_coord_t content_w=lv_obj_get_width(w->content);
    if(content_w<=0){
        content_w=lv_obj_get_width(&w->obj);
    }

    //第一行中心的初始位置
    lv_coord_t view_h=lv_obj_get_height(&w->obj);
    if(view_h<=0){
        view_h=1;
    }

    //逐行往下走
    lv_coord_t cursor=view_h/2;

    //填充数据
    for(size_t i=0;i<w->count;i++){
        const lyrics_line_t *doc_line=&w->doc->lines[i];

        lv_coord_t main_h=lyrics_renderer_main_line_height(w->renderer);
        if(main_h<=0){
            main_h=1;
        }
        lv_coord_t main_w=lyrics_renderer_estimate_width(w->renderer,doc_line->text,false);
        if(main_w<=0){
            main_w=1;
        }

        bool has_trans=lyrics_renderer_line_has_translation(w->renderer,(int)i);
        lv_coord_t trans_h=has_trans ? lyrics_renderer_translation_line_height(w->renderer) : 0;
        lv_coord_t trans_w=has_trans ? lyrics_renderer_estimate_width(w->renderer,doc_line->translation,true) : 0;
        if(has_trans && (trans_w<=0 || trans_h<=0)){
            has_trans=false;
            trans_w=0;
            trans_h=0;
        }

        lv_coord_t gap=has_trans ? w->translation_gap : 0;
        lv_coord_t line_w=(trans_w>main_w) ? trans_w : main_w;
        lv_coord_t line_h=main_h+(has_trans ? gap+trans_h : 0);

        if(line_w<=0 || line_h<=0){
            continue;
        }

        //创建行容器：宽度等于视图宽，原词/翻译各自独立平移
        lyrics_widget_line_t *item=&w->lines[i];

        lv_obj_t *line=lv_obj_create(w->content);
        lv_obj_remove_style_all(line);
        lv_obj_clear_flag(line,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(line,LV_OPA_TRANSP,0);
        lv_obj_set_size(line,content_w,line_h);
        lv_obj_set_pos(line,0,cursor-line_h/2);

        item->line=line;
        item->height=line_h;
        item->center_y=cursor;
        item->factor=0;
        item->main_w=main_w;
        item->trans_w=has_trans ? trans_w : 0;
        item->main_x=(main_w<=content_w) ? (content_w-main_w)/2 : 0;
        item->trans_x=(item->trans_w<=content_w) ? (content_w-item->trans_w)/2 : 0;
        item->main_cur=item->main_x;
        item->main_tgt=item->main_x;
        item->trans_cur=item->trans_x;
        item->trans_tgt=item->trans_x;
        item->main_src_set=false;
        item->trans_src_set=false;

        lv_coord_t main_x=item->main_x;
        //原词基础层，未渲染前显示同尺寸占位方块
        item->base_main=lv_img_create(line);
        lv_obj_set_pos(item->base_main,main_x,0);
        lv_obj_set_size(item->base_main,main_w,main_h);
        lv_obj_set_style_img_recolor(item->base_main,w->color_dim,0);
        lv_obj_set_style_img_recolor_opa(item->base_main,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(item->base_main,w->color_dim,0);
        lv_obj_set_style_bg_opa(item->base_main,LV_OPA_COVER,0);
        lv_obj_set_style_radius(item->base_main,4,0);

        //原词高亮层
        item->hl_main=lv_obj_create(line);
        lv_obj_remove_style_all(item->hl_main);
        lv_obj_clear_flag(item->hl_main,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(item->hl_main,LV_OPA_TRANSP,0);
        lv_obj_set_size(item->hl_main,0,main_h);
        lv_obj_set_pos(item->hl_main,main_x,0);

        item->hl_main_img=lv_img_create(item->hl_main);
        lv_obj_set_pos(item->hl_main_img,0,0);
        lv_obj_set_size(item->hl_main_img,main_w,main_h);
        lv_obj_set_style_img_recolor(item->hl_main_img,w->color_highlight,0);
        lv_obj_set_style_img_recolor_opa(item->hl_main_img,LV_OPA_COVER,0);

        if(has_trans){
            lv_coord_t trans_x=item->trans_x;
            //翻译基础层，未渲染前显示同尺寸占位方块
            item->base_trans=lv_img_create(line);
            lv_obj_set_pos(item->base_trans,trans_x,main_h+gap);
            lv_obj_set_size(item->base_trans,trans_w,trans_h);
            lv_obj_set_style_img_recolor(item->base_trans,w->color_dim,0);
            lv_obj_set_style_img_recolor_opa(item->base_trans,LV_OPA_COVER,0);
            lv_obj_set_style_bg_color(item->base_trans,w->color_dim,0);
            lv_obj_set_style_bg_opa(item->base_trans,LV_OPA_COVER,0);
            lv_obj_set_style_radius(item->base_trans,4,0);

            //翻译高亮层
            item->hl_trans=lv_obj_create(line);
            lv_obj_remove_style_all(item->hl_trans);
            lv_obj_clear_flag(item->hl_trans,LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_bg_opa(item->hl_trans,LV_OPA_TRANSP,0);
            lv_obj_set_size(item->hl_trans,0,trans_h);
            lv_obj_set_pos(item->hl_trans,trans_x,main_h+gap);

            item->hl_trans_img=lv_img_create(item->hl_trans);
            lv_obj_set_pos(item->hl_trans_img,0,0);
            lv_obj_set_size(item->hl_trans_img,trans_w,trans_h);
            lv_obj_set_style_img_recolor(item->hl_trans_img,w->color_highlight,0);
            lv_obj_set_style_img_recolor_opa(item->hl_trans_img,LV_OPA_COVER,0);
        }

        //推进cursor
        lv_coord_t next_h=(i+1<w->count) ? lyrics_widget_line_height(w,(int)i+1) : line_h;
        cursor+=line_h/2+w->line_space+next_h/2;
    }

    lv_coord_t last_h=w->lines[w->count-1].height;
    if(last_h<=0){
        last_h=1;
    }

    //计算content高度
    w->content_h=w->lines[w->count-1].center_y+last_h/2+view_h/2;
    lv_obj_set_height(w->content,w->content_h);
    lv_obj_set_y(w->content,0);

    //重置滚动和focus
    w->content_y=0;
    w->content_y_target=0;
    lv_obj_set_height(w->focus,0);

    lyrics_widget_sync_sources(&w->obj);

    return ESP_OK;
}

static lv_coord_t lyrics_widget_step(lv_coord_t cur,lv_coord_t tgt){
    lv_coord_t d=tgt-cur;
    if(d==0){
        return cur;
    }

    lv_coord_t step=d/3;
    if(step==0){
        step=(d>0) ? 1 : -1;
    }
    lv_coord_t next=cur+step;
    if(d<=1 && d>=-1){
        next=tgt;
    }
    return next;
}

static void lyrics_widget_follow(lv_obj_t *base,lv_obj_t *hl,
                                 lv_coord_t view_w,lv_coord_t width,
                                 lv_coord_t rest,lv_coord_t offset,
                                 lv_coord_t *cur,lv_coord_t *tgt){
    if(width<=view_w){
        *tgt=rest;
    }else{
        lv_coord_t front=rest+offset;
        lv_coord_t desired=view_w/2-front;
        lv_coord_t min_x=view_w-width;
        if(desired>0){
            desired=0;
        }
        if(desired<min_x){
            desired=min_x;
        }
        *tgt=desired;
    }

    lv_coord_t dx=*tgt-*cur;
    if(dx!=0){
        lv_coord_t step=dx/3;
        if(step==0){
            step=(dx>0) ? 1 : -1;
        }
        *cur+=step;
        if(dx<=1 && dx>=-1){
            *cur=*tgt;
        }
    }

    if(base!=NULL){
        lv_obj_set_x(base,*cur);
    }
    if(hl!=NULL){
        lv_obj_set_x(hl,*cur);
    }
}

static bool lyrics_widget_reaching_end(const lyrics_doc_t *doc,int index,uint32_t position_ms){
    if(doc==NULL || index<0 || (size_t)index>=doc->count){
        return false;
    }

    const lyrics_line_t *line=&doc->lines[index];
    if(line->end_ms<=line->start_ms){
        return false;
    }

    return ((uint64_t)position_ms+LYRICS_FINISH_LEAD_MS>=(uint64_t)line->end_ms);
}

void lyrics_widget_sync_sources(lv_obj_t *obj){
    if(obj==NULL){
        return;
    }
    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    if(w->renderer==NULL || w->lines==NULL){
        return;
    }

    lv_coord_t content_w=lv_obj_get_width(w->content);
    if(content_w<=0){
        content_w=lv_obj_get_width(&w->obj);
    }
    lv_coord_t slot_h=lyrics_renderer_main_line_height(w->renderer);
    if(slot_h<=0){
        slot_h=1;
    }
    lv_coord_t gap=lyrics_renderer_translation_gap(w->renderer);
    lv_coord_t trans_slot_h=lyrics_renderer_translation_line_height(w->renderer);

    for(size_t i=0;i<w->count;i++){
        lyrics_widget_line_t *item=&w->lines[i];
        if(item->line==NULL){
            continue;
        }

        if(!item->main_src_set && item->base_main!=NULL){
            const lv_img_dsc_t *img=lyrics_renderer_line_img(w->renderer,(int)i,false);
            if(img!=NULL && img->data!=NULL){
                lv_coord_t aw=lyrics_renderer_line_width(w->renderer,(int)i,false);
                lv_coord_t ah=lyrics_renderer_line_height(w->renderer,(int)i,false);
                lv_coord_t y=(slot_h>ah) ? ((slot_h-ah)/2) : 0;

                item->main_w=aw;
                item->main_x=(aw<=content_w) ? (content_w-aw)/2 : 0;
                item->main_cur=item->main_x;
                item->main_tgt=item->main_x;

                lv_img_set_src(item->base_main,img);
                lv_obj_set_size(item->base_main,aw,ah);
                lv_obj_set_pos(item->base_main,item->main_x,y);
                lv_obj_set_style_bg_opa(item->base_main,LV_OPA_TRANSP,0);
                if(item->hl_main!=NULL){
                    lv_obj_set_pos(item->hl_main,item->main_x,y);
                    lv_obj_set_height(item->hl_main,ah);
                }
                if(item->hl_main_img!=NULL){
                    lv_img_set_src(item->hl_main_img,img);
                    lv_obj_set_size(item->hl_main_img,aw,ah);
                }
                item->main_src_set=true;
            }
        }

        if(!item->trans_src_set && item->base_trans!=NULL){
            const lv_img_dsc_t *img=lyrics_renderer_line_img(w->renderer,(int)i,true);
            if(img!=NULL && img->data!=NULL){
                lv_coord_t tw=lyrics_renderer_line_width(w->renderer,(int)i,true);
                lv_coord_t th=lyrics_renderer_line_height(w->renderer,(int)i,true);
                lv_coord_t ty=slot_h+gap;
                lv_coord_t y=ty+((trans_slot_h>th) ? ((trans_slot_h-th)/2) : 0);

                item->trans_w=tw;
                item->trans_x=(tw<=content_w) ? (content_w-tw)/2 : 0;
                item->trans_cur=item->trans_x;
                item->trans_tgt=item->trans_x;

                lv_img_set_src(item->base_trans,img);
                lv_obj_set_size(item->base_trans,tw,th);
                lv_obj_set_pos(item->base_trans,item->trans_x,y);
                lv_obj_set_style_bg_opa(item->base_trans,LV_OPA_TRANSP,0);
                if(item->hl_trans!=NULL){
                    lv_obj_set_pos(item->hl_trans,item->trans_x,y);
                    lv_obj_set_height(item->hl_trans,th);
                }
                if(item->hl_trans_img!=NULL){
                    lv_img_set_src(item->hl_trans_img,img);
                    lv_obj_set_size(item->hl_trans_img,tw,th);
                }
                item->trans_src_set=true;
            }
        }
    }
}

void lyrics_widget_set_position(lv_obj_t *obj,uint32_t position_ms){
    if(obj==NULL){
        return;
    }

    lyrics_widget_t *w=(lyrics_widget_t *)obj;
    if(w->doc==NULL || w->renderer==NULL || w->lines==NULL || w->count==0){
        return;
    }

    int index=lyrics_line_at(w->doc,position_ms);
    if(index==-1){
        return;
    }

    if(index!=w->cur_line){
        //旧行的高亮全部收掉，横向归位
        if(w->cur_line>=0 && w->cur_line<(int)w->count){
            lyrics_widget_line_t *old=&w->lines[w->cur_line];
            if(old->hl_main){
                old->hl_main_cur=0;
                lv_obj_set_width(old->hl_main,0);
            }
            if(old->hl_trans){
                old->hl_trans_cur=0;
                lv_obj_set_width(old->hl_trans,0);
            }
            old->main_cur=old->main_x;
            old->main_tgt=old->main_x;
            old->trans_cur=old->trans_x;
            old->trans_tgt=old->trans_x;
            if(old->base_main!=NULL){
                lv_obj_set_x(old->base_main,old->main_x);
            }
            if(old->hl_main!=NULL){
                lv_obj_set_x(old->hl_main,old->main_x);
            }
            if(old->base_trans!=NULL){
                lv_obj_set_x(old->base_trans,old->trans_x);
            }
            if(old->hl_trans!=NULL){
                lv_obj_set_x(old->hl_trans,old->trans_x);
            }
        }

        w->cur_line=index;

        //focus高度跟着当前行
        lv_obj_set_height(w->focus,w->lines[index].height+24);
        lv_obj_align(w->focus,LV_ALIGN_CENTER,0,0);
    }

    //计算滚动目标
    lv_coord_t view_h=lv_obj_get_height(&w->obj);
    lv_coord_t min_y=view_h-w->content_h;
    if(min_y>0){
        min_y=0;
    }

    lv_coord_t target=view_h/2-w->lines[index].center_y;
    if(target>0){
        target=0;
    }
    if(target<min_y){
        target=min_y;
    }

    w->content_y_target=target;

    //平滑滚动
    lv_coord_t dy=w->content_y_target-w->content_y;
    if(dy!=0){
        lv_coord_t step=dy/3;
        if(step==0){
            step=(dy>0) ? 1 : -1;
        }
        w->content_y+=step;
        if(dy<=1 && dy>=-1){
            w->content_y=w->content_y_target;
        }
        lv_obj_set_y(w->content,w->content_y);
    }

    //更新factor和颜色
    for(size_t i=0;i<w->count;i++){
        uint8_t target=(i==(size_t)index) ? 255 : 0;
        if(w->lines[i].factor==target){
            continue;
        }
        
        int f=w->lines[i].factor;
        if(f<target){
            f+=24;
            if(f>255){
                f=255;
            }
        }else{
            f-=24;
            if(f<0){
                f=0;
            }
        }
        w->lines[i].factor=(uint8_t)f;

        lv_color_t color=lv_color_mix(w->color_normal,w->color_dim,(uint8_t)f);
        if(w->lines[i].base_main){
            lv_obj_set_style_img_recolor(w->lines[i].base_main,color,0);
        }
        if(w->lines[i].base_trans){
            lv_obj_set_style_img_recolor(w->lines[i].base_trans,color,0);
        }
    }

    //更新高亮进度
    uint32_t progress=lyrics_line_progress_ex(w->doc,index,position_ms);

    //原词、翻译各自横向跟随滚动（互不联动）
    lyrics_widget_line_t *cur=&w->lines[index];
    lv_coord_t view_w=lv_obj_get_width(&w->obj);
    lv_coord_t main_off=lyrics_renderer_line_offset_x(w->renderer,index,false,progress);
    bool finish=lyrics_widget_reaching_end(w->doc,index,position_ms);
    if(finish){
        main_off=cur->main_w;
    }

    lyrics_widget_follow(cur->base_main,cur->hl_main,view_w,cur->main_w,
                         cur->main_x,main_off,&cur->main_cur,&cur->main_tgt);

    if(cur->hl_main){
        if(finish){
            cur->hl_main_cur=cur->main_w;
        }else{
            cur->hl_main_cur=lyrics_widget_step(cur->hl_main_cur,main_off);
        }
        if(lv_obj_get_width(cur->hl_main)!=cur->hl_main_cur){
            lv_obj_set_width(cur->hl_main,cur->hl_main_cur);
        }
    }

    if(cur->base_trans!=NULL){
        lv_coord_t trans_off=lyrics_renderer_line_offset_x(w->renderer,index,true,progress);
        if(finish){
            trans_off=cur->trans_w;
        }
        lyrics_widget_follow(cur->base_trans,cur->hl_trans,view_w,cur->trans_w,
                             cur->trans_x,trans_off,&cur->trans_cur,&cur->trans_tgt);
        if(cur->hl_trans){
            if(finish){
                cur->hl_trans_cur=cur->trans_w;
            }else{
                cur->hl_trans_cur=lyrics_widget_step(cur->hl_trans_cur,trans_off);
            }
            if(lv_obj_get_width(cur->hl_trans)!=cur->hl_trans_cur){
                lv_obj_set_width(cur->hl_trans,cur->hl_trans_cur);
            }
        }
    }
}
