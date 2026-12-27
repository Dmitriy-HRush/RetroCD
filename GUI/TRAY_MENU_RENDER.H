#ifndef RCD_TRAY_MENU_RENDER_H
#define RCD_TRAY_MENU_RENDER_H
/* Shared decoder and NT4 direct palette rendering. The legacy Win9x
 * bitmap/icon creation path uses the same decoder as before. */
static int MenuBase64Digit(char value)
{
    if (value >= 'A' && value <= 'Z')
        return value - 'A';
    if (value >= 'a' && value <= 'z')
        return value - 'a' + 26;
    if (value >= '0' && value <= '9')
        return value - '0' + 52;
    if (value == '+') return 62;
    if (value == '/') return 63;
    return -1;
}

static BOOL MenuDecodeBase64(const char *encoded, BYTE *out, unsigned expected)
{
    unsigned size;
    unsigned state;
    DWORD bits;
    int digit;

    size = 0;
    state = 0;
    bits = 0;
    while (*encoded && *encoded != '=') {
        digit = MenuBase64Digit(*encoded++);
        if (digit < 0)
            return FALSE;
        bits = (bits << 6) | (DWORD)digit;
        state += 6;
        if (state >= 8) {
            state -= 8;
            if (size >= expected)
                return FALSE;
            out[size++] = (BYTE)(bits >> state);
        }
    }
    return size == expected;
}

/* NT4 can lose the AND mask when building an icon from the monochrome
 * bitmap. Draw only opaque palette pixels into the already-painted
 * menu background; both normal and highlight colors remain intact. */
static BOOL DrawNtTrayMenuPixels(HDC dc,int left,int top,UINT icon,BOOL disabled)
{
    BYTE palette[RCD_MENU_PALETTE_COLORS * 3];
    BYTE pixels[RCD_MENU_ICON_SIZE * RCD_MENU_ICON_SIZE];
    UINT x,y,index,gray;
    const BYTE *rgb;
    COLORREF color;

    if(icon>=RCD_MENU_ICON_COUNT ||
       !MenuDecodeBase64(rcdMenuPaletteBase64,palette,sizeof(palette)) ||
       !MenuDecodeBase64(rcdMenuImageBase64[icon],pixels,sizeof(pixels)))
        return FALSE;
    for(y=0;y<RCD_MENU_ICON_SIZE;++y){
        for(x=0;x<RCD_MENU_ICON_SIZE;++x){
            index=pixels[y*RCD_MENU_ICON_SIZE+x];
            if(index>=RCD_MENU_PALETTE_COLORS)continue;
            rgb=palette+index*3;
            if(disabled){
                gray=30*rgb[0]+59*rgb[1]+11*rgb[2]<12800?128:192;
                color=RGB(gray,gray,gray);
            }else color=RGB(rgb[0],rgb[1],rgb[2]);
            SetPixel(dc,left+(int)x,top+(int)y,color);
        }
    }
    return TRUE;
}
#endif
