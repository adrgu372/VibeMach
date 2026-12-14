/* CPU transforms and painter-sorts a cube. GPU rasterizes all triangles in one
 * job per frame with a flat QPU shader. No textures, depth buffer or GLES. */
#include "../lib/vibe.h"
#define MAXSIDE 256
static const int16_t sine[64]={
0,100,200,297,392,483,569,650,724,792,851,903,946,980,1004,1019,1024,1019,1004,980,946,903,851,792,724,650,569,483,392,297,200,100,0,-100,-200,-297,-392,-483,-569,-650,-724,-792,-851,-903,-946,-980,-1004,-1019,-1024,-1019,-1004,-980,-946,-903,-851,-792,-724,-650,-569,-483,-392,-297,-200,-100
};
static const uint8_t face[6][4]={{0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3}};
static const uint32_t colors[6]={0xffd24b55,0xff38a4dc,0xffd9af49,0xff46b780,0xff9b78e5,0xffdc8145};
static unsigned scene(unsigned step,unsigned side,uint32_t *tri) {
    int x[8],y[8],z[8],depth[6],order[6];
    int c=sine[(step+16)&63],s=sine[step&63];
    unsigned angle=(step/2+9)&63;
    int c2=sine[(angle+16)&63],s2=sine[angle];
    for(unsigned i=0;i<8;i++) {
        int a=(i&1)?40:-40,b=(i&2)?40:-40,d=(i&4)?40:-40;
        int rx=(a*c+d*s)/1024,rz=(-a*s+d*c)/1024;
        int ry=(b*c2-rz*s2)/1024;
        z[i]=(b*s2+rz*c2)/1024;
        int den=220+z[i];
        x[i]=(int)side/2+rx*(int)side*2/(den*3);
        y[i]=(int)side/2+ry*(int)side*2/(den*3);
    }
    for(int f=0;f<6;f++) {
        depth[f]=0;order[f]=f;
        for(int j=0;j<4;j++) depth[f]+=z[face[f][j]];
    }
    for(int i=1;i<6;i++) {
        int f=order[i],j=i;
        while(j>0&&depth[order[j-1]]<depth[f]){order[j]=order[j-1];j--;}
        order[j]=f;
    }
    unsigned n=0;
    for(unsigned i=0;i<6;i++) {
        int f=order[i];
        for(unsigned j=1;j<3;j++) {
            unsigned a=face[f][0],b=face[f][j],d=face[f][j+1];
            if((x[b]-x[a])*(y[d]-y[a])==(x[d]-x[a])*(y[b]-y[a])) continue;
            uint32_t *t=tri+7*n++;
            t[0]=x[a];t[1]=y[a];t[2]=x[b];t[3]=y[b];t[4]=x[d];t[5]=y[d];t[6]=colors[f];
        }
    }
    return n;
}
static void present(kapi_t *k,int wid,const uint32_t *p,unsigned side) {
    int w,h;uint32_t *dst=k->window_get_buffer(wid,&w,&h);
    if(!dst||w<=0||h<=0) return;
    unsigned area=(unsigned)(w<h?w:h),dx=((unsigned)w-area)/2,dy=((unsigned)h-area)/2;
    for(int yy=0;yy<h;yy++) {
        unsigned y=(unsigned)yy;
        for(int xx=0;xx<w;xx++) {
            unsigned x=(unsigned)xx;
            if(x<dx||x>=dx+area||y<dy||y>=dy+area) dst[y*(unsigned)w+x]=0x00101010;
            else dst[y*(unsigned)w+x]=p[((y-dy)*side/area)*side+(x-dx)*side/area]&0xffffffu;
        }
    }
    k->window_invalidate(wid);
}
static void title(kapi_t *k,int wid,unsigned fps) {
    char buf[64],rev[12];unsigned n=0;
    strcpy(buf,"V3D cube - ");unsigned len=0;while(buf[len])len++;
    do {rev[n++]=(char)('0'+fps%10);fps/=10;}while(fps&&n<sizeof(rev));
    while(n)buf[len++]=rev[--n];
    strcpy(buf+len," FPS");
    if(k->window_set_title) k->window_set_title(wid,buf);
}
int main(kapi_t *k,int argc,char **argv) {
    if(k->version<5||!k->v3d_batch||!k->v3d_available||!k->v3d_available()) {
        k->puts("V3D KAPI 5 unavailable; check boot log.\n");return 1;
    }
    unsigned side=128;int bench=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--256")) side=256;
        else if(!strcmp(argv[i],"--bench")) bench=1;
        else {k->puts("Usage: v3dcube [--256] [--bench]\n");return 1;}
    }
    uint32_t *p=k->malloc(side*side*4u);if(!p) return 1;
    uint32_t t[12*7];int wid=-1,rc=0;
    unsigned n=scene(0,side,t);
    rc=k->v3d_batch(side,t,n,0xff101010u,p,side*side);
    if(rc) goto done;
    if(!bench) {
        if(!k->window_create||!k->window_get_buffer||!k->window_poll_event||!k->window_invalidate||!k->window_destroy) {
            k->puts("Run from the desktop terminal, or use --bench.\n");rc=-1;goto done;
        }
        wid=k->window_create(100,100,384,412,"V3D cube");if(wid<0){rc=-1;goto done;}
    }
    unsigned long start=k->get_uptime_ticks(),last=start;
    unsigned frames=0,interval=0;
    for(;;) {
        if(!bench) {
            int ev,a,b,c;
            while(k->window_poll_event(wid,&ev,&a,&b,&c)) if(ev==WIN_EVENT_CLOSE) goto done;
        }
        n=scene(frames,side,t);
        rc=k->v3d_batch(side,t,n,0xff101010u,p,side*side);
        if(rc) goto done;
        if(!bench) present(k,wid,p,side);
        ++frames;++interval;
        unsigned long now=k->get_uptime_ticks(),elapsed=now-last;
        if(!bench&&elapsed>=100) {title(k,wid,(unsigned)(interval*100ul/elapsed));last=now;interval=0;}
        if(bench&&frames==64) {
            elapsed=now-start;
            k->puts("64 frames, side=");k->print_int(side);k->puts(", elapsed ticks (10ms)=");k->print_int((int)elapsed);
            k->puts(", average FPS=");k->print_int(elapsed?(int)(frames*100ul/elapsed):0);k->puts("\n");break;
        }
        k->yield();
    }
done:
    if(wid>=0)k->window_destroy(wid);
    if(rc){k->puts("V3D cube FAIL rc=");k->print_int(rc);k->puts("\n");}
    k->free(p);return rc?1:0;
}
