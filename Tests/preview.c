// Draws a still of a generated world to a PPM file: preview <kind> <seed> <time> <out.ppm>
#include "ll_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
int main(int c, char **v) {
    int kind=atoi(v[1]); LLWorld *w=ll_create(kind,atoi(v[2])); float day=atof(v[3]);
    uint8_t *tex=malloc(LL_ATLAS*LL_ATLAS*4); ll_paint_atlas(tex);
    int sx,sy,sz; ll_size(w,&sx,&sy,&sz); int W=960,H=600; float *zb=malloc(W*H*4); float *img=malloc(W*H*12);
    float px,py,pz; ll_spawn_point(w,&px,&py,&pz);
    float e[3]={px-3,py+(kind==1?0:11),pz+30}, t[3]={px,py-1,pz}; if(kind==1){e[0]=sx*1.15f;e[1]=sy*1.0f;e[2]=sz*1.5f;t[0]=sx/2;t[1]=9;t[2]=sz/2;}
    ll_set_sun(w,day); while(ll_next_dirty(w)>=0);
    float f[3]={t[0]-e[0],t[1]-e[1],t[2]-e[2]},l=sqrtf(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]); for(int i=0;i<3;i++)f[i]/=l;
    float rl=sqrtf(f[0]*f[0]+f[2]*f[2]), r[3]={-f[2]/rl,0,f[0]/rl}, u[3]={r[1]*f[2]-r[2]*f[1],r[2]*f[0]-r[0]*f[2],r[0]*f[1]-r[1]*f[0]};
    for(int i=0;i<W*H;i++){zb[i]=1e9; float g=(float)(i/W)/H; img[i*3]=(.5f+.45f*g)*(.2f+.8f*day);img[i*3+1]=(.45f+.3f*g)*(.2f+.8f*day);img[i*3+2]=(.85f)*(.3f+.7f*day);}
    for(int part=0;part<LL_PART_COUNT;part++) for(int ch=0;ch<ll_chunk_count(w);ch++){ LLMesh m; ll_mesh(w,ch,&m); LLPart *p=&m.parts[part];
      for(int i=0;i<p->index_count;i+=3){ float S[3][5]; int ok=1; for(int k=0;k<3;k++){ int q=p->indices[i+k]; float d[3]; for(int a=0;a<3;a++)d[a]=p->positions[q*3+a]-e[a];
          float X=d[0]*r[0]+d[1]*r[1]+d[2]*r[2],Y=d[0]*u[0]+d[1]*u[1]+d[2]*u[2],Z=d[0]*f[0]+d[1]*f[1]+d[2]*f[2]; if(Z<.2f){ok=0;break;}
          S[k][0]=W/2+X/Z*H*1.05f; S[k][1]=H/2-Y/Z*H*1.05f; S[k][2]=1/Z; S[k][3]=p->uvs[q*2]/Z; S[k][4]=p->uvs[q*2+1]/Z; }
        if(!ok)continue; float A=(S[1][0]-S[0][0])*(S[2][1]-S[0][1])-(S[2][0]-S[0][0])*(S[1][1]-S[0][1]); if(A>=0)continue;
        int x0=fmaxf(0,fminf(fminf(S[0][0],S[1][0]),S[2][0])),x1=fminf(W-1,fmaxf(fmaxf(S[0][0],S[1][0]),S[2][0])+1),y0=fmaxf(0,fminf(fminf(S[0][1],S[1][1]),S[2][1])),y1=fminf(H-1,fmaxf(fmaxf(S[0][1],S[1][1]),S[2][1])+1);
        for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){ float gx=x+.5f,gy=y+.5f,b[3]; b[0]=((S[1][0]-gx)*(S[2][1]-gy)-(S[2][0]-gx)*(S[1][1]-gy))/A; b[1]=((S[2][0]-gx)*(S[0][1]-gy)-(S[0][0]-gx)*(S[2][1]-gy))/A; b[2]=1-b[0]-b[1];
          if(b[0]<0||b[1]<0||b[2]<0)continue; float o[3]; for(int a=0;a<3;a++)o[a]=b[0]*S[0][a+2]+b[1]*S[1][a+2]+b[2]*S[2][a+2]; float Z=1/o[0]; if(Z>zb[y*W+x])continue;
          int tx=o[1]*Z*LL_ATLAS,ty=(1-o[2]*Z)*LL_ATLAS; uint8_t *T=tex+(ty*LL_ATLAS+tx)*4; float al=T[3]/255.f; if(part<2)zb[y*W+x]=Z;
          float ti[3]={1,1,1}; if(part!=1){ti[0]=.2f+.8f*day;ti[1]=.24f+.76f*day;ti[2]=.42f+.58f*day;} for(int a=0;a<3;a++) img[(y*W+x)*3+a]=img[(y*W+x)*3+a]*(1-al)+T[a]/255.f*ti[a]*al; } }
      ll_mesh_free(&m); }
    FILE *o=fopen(v[4],"wb"); fprintf(o,"P6 %d %d 255\n",W,H); for(int i=0;i<W*H*3;i++)fputc((int)(fminf(1,img[i])*255),o); fclose(o); ll_destroy(w); }
