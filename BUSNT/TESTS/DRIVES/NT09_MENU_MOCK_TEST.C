/* Host-only test of the actual NT4 direct palette renderer. */
#include <stdio.h>
#include <assert.h>
typedef unsigned char BYTE;
typedef unsigned int UINT,DWORD,COLORREF;
typedef int BOOL,HDC;
#define TRUE 1
#define FALSE 0
#define RGB(r,g,b) ((COLORREF)((r)|((g)<<8)|((b)<<16)))
#include "../../../GUI/TRAY_MENU_PIXELS.H"
#define BG 0x123456UL
static COLORREF surface[RCD_MENU_ICON_SIZE][RCD_MENU_ICON_SIZE];
static unsigned writes;
static COLORREF SetPixel(HDC dc,int x,int y,COLORREF color)
{
    assert(dc==1 && x>=10 && y>=20 &&
           x<10+RCD_MENU_ICON_SIZE && y<20+RCD_MENU_ICON_SIZE);
    surface[y-20][x-10]=color;++writes;return color;
}
#include "../../../GUI/TRAY_MENU_RENDER.H"
int main(void)
{
    BYTE palette[RCD_MENU_PALETTE_COLORS*3],pixels[RCD_MENU_ICON_SIZE*RCD_MENU_ICON_SIZE];
    UINT icon,x,y,index,visible,transparent,gray,disabled;
    COLORREF expected;const BYTE *rgb;
    assert(MenuDecodeBase64(rcdMenuPaletteBase64,palette,sizeof(palette)));
    for(icon=0;icon<RCD_MENU_ICON_COUNT;++icon){
        assert(MenuDecodeBase64(rcdMenuImageBase64[icon],pixels,sizeof(pixels)));
        for(disabled=0;disabled<2;++disabled){
            writes=visible=transparent=0;
            for(y=0;y<RCD_MENU_ICON_SIZE;++y)
                for(x=0;x<RCD_MENU_ICON_SIZE;++x)surface[y][x]=BG;
            assert(DrawNtTrayMenuPixels(1,10,20,icon,(BOOL)disabled));
            for(y=0;y<RCD_MENU_ICON_SIZE;++y){
                for(x=0;x<RCD_MENU_ICON_SIZE;++x){
                    index=pixels[y*RCD_MENU_ICON_SIZE+x];
                    if(index>=RCD_MENU_PALETTE_COLORS){++transparent;expected=BG;}
                    else {
                        ++visible;rgb=palette+index*3;
                        if(disabled){gray=30*rgb[0]+59*rgb[1]+11*rgb[2]<12800?128:192;expected=RGB(gray,gray,gray);}
                        else expected=RGB(rgb[0],rgb[1],rgb[2]);
                    }
                    assert(surface[y][x]==expected);
                }
            }
            assert(transparent && visible && writes==visible);
        }
    }
    writes=0;assert(!DrawNtTrayMenuPixels(1,10,20,RCD_MENU_ICON_COUNT,0) && !writes);
    puts("NT09 menu palette transparency PASS (11 icons, normal and disabled)");
    return 0;
}
