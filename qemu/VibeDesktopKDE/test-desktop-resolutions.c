#define DESKTOP_TEST_MAIN test_desktop_original_main
#include "test-desktop.c"
#undef main
static void render_all(void){request_redraw();render_check();}
static void check_fit(int w){
    int work=BOTTOM;
    for(int i=0;i<MAX_WINDOWS;i++){
        window_t *ww=&windows[i];
        if(!ww->w||!ww->h)continue;
        assert(ww->x>=0&&ww->y>=0);
        assert(ww->x+ww->w<=w);
        assert(ww->y+ww->h<=work);
        if(i!=BROWSER){assert(ww->w<=w-8||w<400);assert(ww->h<=work-4||work<300);}
    }
    assert(menu_y()>=4);
    assert(menu_y()+menu_height()<=BOTTOM-2);
}
static void open_and_check(int app,int w){
    close_window(app); /* ensure clean geometry reset */
    open_window(app);
    assert(windows[app].active&&focused_window==app);
    assert(windows[app].x>=0&&windows[app].y>=0&&windows[app].x+windows[app].w<=w&&windows[app].y+windows[app].h<=BOTTOM);
    render_all();
}
static int run(void){
    file_len=(unsigned)strlen(file_text);make_mock_video();make_mock_wav();init_desktop();
    int dims[4][2]={{1920,1080},{1280,720},{1024,768},{640,480}};
    for(int d=0;d<4;d++){
        int w=dims[d][0],h=dims[d][1];
        host_screen_w=(unsigned)w;host_screen_h=(unsigned)h;
        assert(!desktop_display_refresh());
        assert(SCREEN_WIDTH==w&&SCREEN_HEIGHT==h);
        check_fit(w);render_all();
        /* Launcher menu row hit matches painted rows at every size. */
        click(18,DOCK_Y+15);assert(menu_open);render_all();
        int rh=menu_row_h(),my0=menu_y();
        click(MENU_X+80,my0+47+FILES*rh+rh/2);
        assert(!menu_open&&focused_window==FILES&&windows[FILES].active);render_all();
        /* Dock icons must not underlap the fixed tray/notification controls. */
        unsigned saved_pins=pinned_mask;pinned_mask=(1u<<MAX_WINDOWS)-1;
        int step=dock_stride();
        for(int i=0;i<MAX_WINDOWS;i++){
            int dx=dock_x(i);assert(dx>=DOCK_X&&dx+step-3<=TRAY_X-60);
            assert(dock_hit(dx+step/2,DOCK_Y+10)==i);
        }
        render_all();pinned_mask=saved_pins;render_all();
        /* Files toolbar and grid cell hits. */
        open_and_check(FILES,w);
        window_t *fw=&windows[FILES];
        int gx=fw->x+fw->w-74+15,gy=fw->y+TITLE_BAR_HEIGHT+1+22;
        int oldgrid=grid_view;click(gx,gy);assert(grid_view!=oldgrid);click(gx,gy);assert(grid_view==oldgrid);render_all();
        assert(file_count>0);
        int cx=fw->x+1+SIDE+10+12,cy=fw->y+TITLE_BAR_HEIGHT+1+FILE_BODY_Y+12;
        click(cx,cy);assert(file_sel==visible_ids[0]);render_all();
        close_window(FILES);
        /* Settings pages and sliders at this resolution. */
        open_and_check(SETTINGS,w);
        int sx=windows[SETTINGS].x+1, sy=windows[SETTINGS].y+TITLE_BAR_HEIGHT+1;
        click(sx+50,sy+16+38+10);assert(settings_page==1);render_all();
        int oldvol=volume,oldmute=muted;modern_mode=1;
        sound_metrics_t sm=sound_metrics(&windows[SETTINGS]);
        int c=sx+193;
        click(c+20,sy+sm.vbar);assert(muted==0);
        click(c+45,sy+sm.btn1+12);assert(muted!=oldmute);click(c+45,sy+sm.btn1+12);assert(muted==oldmute);
        volume=oldvol;muted=oldmute;
        click(sx+50,sy+16+38*0+10);assert(settings_page==0);render_all();
        click(sx+50,sy+16+38*2+10);assert(settings_page==2);render_all();
        int oldmode=display_mode_index;
        int avail=windows[SETTINGS].w-208;
        int rbw=avail>=544?104:(avail-24)/5;if(rbw<76)rbw=76;int rstep=rbw+6;
        click(c+4*rstep+rbw/2,sy+94+12);
        assert(display_mode_index==4);
        display_mode_index=oldmode;render_all();
        close_window(SETTINGS);
        /* Network app controls: field hit and scan button. */
        wifi_mock=1;
        open_and_check(NETWORK,w);wifi_status_refresh();render_all();
        window_t *nw=&windows[NETWORK];net_metrics_t nm=net_metrics(nw);
        int nx=nw->x+12,ny=nw->y+TITLE_BAR_HEIGHT+12;
        unsigned scans=wifi_scans;
        click(nx+40,ny+nm.wifi_buttons+12);assert(wifi_scans==scans+1);render_all();
        wifi_field=1;click(nx+140,ny+nm.ssid_box+13);assert(wifi_field==0);render_all();
        close_window(NETWORK);wifi_mock=0;
        /* Store controls and visible package row hit. */
        open_and_check(STORE,w);
        store_metrics_t stm=store_metrics(&windows[STORE]);
        int tx=windows[STORE].x+12,ty=windows[STORE].y+TITLE_BAR_HEIGHT+12;
        click(tx+200,ty+stm.fields+stm.step+stm.field_h/2);assert(store_field==1);render_all();
        if(store_visible_rows(&windows[STORE],stm)>0){
            store_count=1;cpstr(store_entries[0].name,24,"hello");cpstr(store_entries[0].version,16,"1.0.0");
            render_all();click(tx+30,ty+stm.list+stm.row_h/2);assert(!strcmp(store_name,"hello"));render_all();
            store_count=0;
        }
        close_window(STORE);
        /* Notes toolbar and editor hit at this resolution. */
        open_and_check(NOTES,w);
        window_t *noww=&windows[NOTES];int nx0=noww->x+1,ny0=noww->y+TITLE_BAR_HEIGHT+1;
        doc.pos=0;click(nx0+44+5*8+4,ny0+56+5);assert(doc.pos>0);render_all();
        close_window(NOTES);
        /* Notifications/tray popup fit and clicks. */
        int oldvol2=volume;modern_mode=1;
        click(TRAY_SOUND_ICON+18,DOCK_Y+15);assert(tray_open==TRAY_SOUND);render_all();
        assert(TRAY_LEFT>=0&&tray_y()>=0);
        click(tray_volume_x()+TRAY_VOLUME_W/2,tray_volume_y()+2);assert(volume==50);render_all();
        click(TRAY_SOUND_ICON+18,DOCK_Y+15);assert(!tray_open);volume=oldvol2;modern_mode=0;
        /* Ensure no leftover windows. */
        for(int i=0;i<MAX_WINDOWS;i++)if(windows[i].active)close_window(i);
        assert(window_count==0);render_all();
    }
    host_screen_w=SCREEN_WIDTH_MAX;host_screen_h=SCREEN_HEIGHT_MAX;assert(!desktop_display_refresh());render_all();
    puts("[RESOLUTIONS] PASS 1920x1080, 1280x720, 1024x768 and 640x480 launcher, dock, app controls and fit");
    return 0;
}
int main(void){return run();}
