/* Ported from user-supplied VibeOS/user/bin/desktop3.c (Vibe compositor v1).
 * Native tile backend and window state declarations are in desktop.c. */
static inline int max_i(int a,int b){return a>b?a:b;}
static inline int min_i(int a,int b){return a<b?a:b;}
static inline damage_t intersect(damage_t a,damage_t b){
    return (damage_t){max_i(a.x0,b.x0),max_i(a.y0,b.y0),min_i(a.x1,b.x1),min_i(a.y1,b.y1)};
}
static inline int nonempty(damage_t r){return r.x0<r.x1&&r.y0<r.y1;}
static inline damage_t screen_rect(void){return (damage_t){0,0,SCREEN_WIDTH,SCREEN_HEIGHT};}
static void add_damage(int x,int y,int w,int h){
    damage_t r=intersect((damage_t){x,y,x+w,y+h},screen_rect());
    if(!nonempty(r))return;
    for(unsigned i=0;i<dirty_n;){
        damage_t a=dirty[i],u={min_i(a.x0,r.x0),min_i(a.y0,r.y0),max_i(a.x1,r.x1),max_i(a.y1,r.y1)};
        unsigned ar=(unsigned)(a.x1-a.x0)*(a.y1-a.y0),rr=(unsigned)(r.x1-r.x0)*(r.y1-r.y0),ur=(unsigned)(u.x1-u.x0)*(u.y1-u.y0);
        if(ur<=ar+rr+64){r=u;dirty[i]=dirty[--dirty_n];i=0;}
        else i++;
    }
    if(dirty_n==DAMAGE_CAP){dirty_n=1;dirty[0]=screen_rect();return;}
    dirty[dirty_n++]=r;
}
static inline int intersects_clip(int x,int y,int w,int h){
    return nonempty(intersect(clip,(damage_t){x,y,x+w,y+h}));
}

static void bring_to_front(int wid) {
    if (wid < 0 || !windows[wid].active) return;

    // Find current position in z-order
    int pos = -1;
    for (int i = 0; i < window_count; i++) {
        if (window_order[i] == wid) {
            pos = i;
            break;
        }
    }

    if (pos < 0) return;
    if(pos==0&&focused_window==wid)return;

    // Shift everything down and put this at front
    for (int i = pos; i > 0; i--) {
        window_order[i] = window_order[i - 1];
    }
    window_order[0] = wid;
    int old=focused_window;
    focused_window = wid;
    if(old>=0){window_t *w=&windows[old];add_damage(w->x-8,w->y-8,w->w+16,w->h+20);}
    window_t *w=&windows[wid];add_damage(w->x-8,w->y-8,w->w+16,w->h+20);
    add_damage(0,BOTTOM,SCREEN_WIDTH,DOCK_HEIGHT);
}

static int window_at_point(int x, int y) {
    // Check in z-order (front to back)
    for (int i = 0; i < window_count; i++) {
        int wid = window_order[i];
        window_t *w = &windows[wid];
        if (w->active && !w->minimized) {
            if (x >= w->x && x < w->x + w->w &&
                y >= w->y && y < w->y + w->h) {
                return wid;
            }
        }
    }
    return -1;
}


static const uint8_t cursor_bits[16 * 16] = {
    1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    1,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,
    1,2,2,1,0,0,0,0,0,0,0,0,0,0,0,0,
    1,2,2,2,1,0,0,0,0,0,0,0,0,0,0,0,
    1,2,2,2,2,1,0,0,0,0,0,0,0,0,0,0,
    1,2,2,2,2,2,1,0,0,0,0,0,0,0,0,0,
    1,2,2,2,2,2,2,1,0,0,0,0,0,0,0,0,
    1,2,2,2,2,2,2,2,1,0,0,0,0,0,0,0,
    1,2,2,2,2,2,2,2,2,1,0,0,0,0,0,0,
    1,2,2,2,2,2,1,1,1,1,1,0,0,0,0,0,
    1,2,2,1,2,2,1,0,0,0,0,0,0,0,0,0,
    1,2,1,1,2,2,1,0,0,0,0,0,0,0,0,0,
    1,1,0,0,1,2,2,1,0,0,0,0,0,0,0,0,
    1,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0,
    0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0,
};

