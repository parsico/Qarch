/* Three separable box passes approximate a Gaussian; computed once per cache entry. */
static bool blur_scene_rgba(uint8_t *rgba,int w,int h) {
    size_t bytes=(size_t)w*h*4;
    uint8_t *tmp=malloc(bytes);
    if(!tmp) return false;
    for(size_t i=0;i<bytes;i+=4) for(int c=0;c<3;c++)
        rgba[i+c]=(rgba[i+c]*rgba[i+3]+127)/255;
    const int radius=3, count=7;
    for(int pass=0;pass<3;pass++) for(int axis=0;axis<2;axis++) {
        int lines=axis ? w : h, len=axis ? h : w;
        for(int line=0;line<lines;line++) for(int c=0;c<4;c++) {
            int sum=0;
            for(int k=-radius;k<=radius;k++) {
                int pos=k<0 ? 0 : k>=len ? len-1 : k;
                sum+=rgba[4*(axis ? pos*w+line : line*w+pos)+c];
            }
            for(int pos=0;pos<len;pos++) {
                tmp[4*(axis ? pos*w+line : line*w+pos)+c]=(uint8_t)(sum/count);
                int lo=pos-radius,hi=pos+radius+1;
                if(lo<0) lo=0;
                if(hi>=len) hi=len-1;
                sum+=rgba[4*(axis ? hi*w+line : line*w+hi)+c]-rgba[4*(axis ? lo*w+line : line*w+lo)+c];
            }
        }
        memcpy(rgba,tmp,bytes);
    }
    for(size_t i=0;i<bytes;i+=4) if(rgba[i+3]) for(int c=0;c<3;c++) {
        int v=rgba[i+c]*255/rgba[i+3]; rgba[i+c]=(uint8_t)(v>255 ? 255 : v);
    }
    free(tmp); return true;
}
