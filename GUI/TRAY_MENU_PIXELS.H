/* 14x14 menu artwork from RetroCD-menu-RU-EN.zip. 255 is transparent. */
#ifndef RCD_TRAY_MENU_PIXELS_H
#define RCD_TRAY_MENU_PIXELS_H
#define RCD_MENU_ICON_SIZE 14
#define RCD_MENU_PALETTE_COLORS 94
enum {
    RCD_MENU_ICON_ABOUT,
    RCD_MENU_ICON_ADD,
    RCD_MENU_ICON_CD,
    RCD_MENU_ICON_DELETE,
    RCD_MENU_ICON_EXIT,
    RCD_MENU_ICON_FOLDER,
    RCD_MENU_ICON_MOUNT,
    RCD_MENU_ICON_SETTINGS,
    RCD_MENU_ICON_UNMOUNT,
    RCD_MENU_ICON_FLAG_EN,
    RCD_MENU_ICON_FLAG_RU,
    RCD_MENU_ICON_COUNT
};
#define RCD_MENU_ICON_NONE 0xFFFFFFFFUL
static const char rcdMenuPaletteBase64[] =
    "AAAAAAD/////wMDAgICAAP8AAQEBdHeCcnWBdXmG1vz98fP4xcnTs7jLsrjNhp3N0fz8z/v88/T4wsfRTbr9Sdr9AggJlpyvgeX9/f39+P39xvr+Rtr8VLn9lnb7eoGTtrzOuPn99/b5tbrOUL79TsD9iH39rLPKrrTK9vb2Y2d0Z2t4TNb0b4n8jZrAkZao6evxxsrUqrHJjZKjjpSmmKPCeX2Hyc/ekJWm6uzzmaXFhIL9Srv2cXN/PfWRUcT8y9HfBQUFGRkZeZ7+W6f9t73R9cj+/fw3RvmWUsH9zdLgFhYWmXj8ULb9yc3Z/fxW2/wfQvieh5W778H8U/qAAwkGkZ7Cy9Lb//xdcnR//wAA//8AgIAAAP//";
static const char *const rcdMenuImageBase64[RCD_MENU_ICON_COUNT] = {
    /* about */ "/////////////////////////wAAAAD//////////wAAAQEBAQAA//////8AAQEBAgIBAQEA/////wABAQECAgEBAQD///8AAQEBAQEBAQEBAQD//wABAQEBAgIBAQEBAP//AAEBAQECAgEBAQEA//8AAQEBAQICAQEBAQD///8AAQEBAgIBAQEA/////wABAQICAgIBAQD//////wAAAQEBAQAA//////////8AAAAA/////////////////////////w==",
    /* add */ "////////////////////////////////////////////////////////////AAAAAAAAAAD//////wACAgICAgICAgD///8AAgMDAwMDAwMDBAD//wADAwMDAwMAAAAAAP//AAQEBAQEBAAFBQAA//8AAwAAAAAAAAUFAAAA/wAAAAAAAAUFBQUFBQD///////8ABQUFBQUFAP///////wAAAAUFAAAA//////////8ABQUA/////////////wAAAAD//w==",
    /* cd */ "/////wYGBwgGBv////////8JCgsMDQ4PBv//////BhAREhMODhQVFv///xcYGRobEg4PHB0eH/8GDSAhGRkiIyQlJicoBgYjIxghKSorLC0uJwwGLzAxIA0JBgYHMjExMDM0MDAMNTYGBgc3GRkZOAY5MTo7PAg9Pj9AGRlBQjE1QxxERUZHSElKSkv/BkwcTS4OTk9QUSUG////QRRSIw5OU0dUVf//////QVYODk5XWEH//////////wY9WQb//////w==",
    /* delete */ "////////////////////////////////////////////////////////////AAAAAAAAAAD//////wACAgICAgICAgD///8AAgMDAwMDAwMDBAD//wADAwMDAAADAwMEAAD/AAQEBAQAWgAEBABaAP8AAwAAAAAAWgAAWgD//wAAAAAAAAAAWloAAP///////////wBaWgD///////////8AWgAAWgD/////////AFoA//8AWgD///////8AAP////8AAA==",
    /* exit */ "////////////////////AAAAAAAAAAD///////8AAgICAgIEAP///////wACW1tbXAQA////////AAJbW1tcBAD/AP////8AAltbW1wEAP8AAP///wACW1sAXAQAAAAFAP//AAJbWwBcBAAFBQUFAP8AAltbW1wEAAAABQD//wACW1tbXAQA/wAA////AAJbW1tcBAD/AP////8AXFxcXFwEAP///////wAAAAAAAAAA/////////////////////////w==",
    /* folder */ "////////////////////AAAAAAD//////////wACAgICAwAAAAAA////AAJbW1tbW1tbWwD///8AW1tbW1tbW1tbAP///wBbAAAAAAAAAAAAAAD/AAACAgICAgICAgICAP8AW1tbW1tbW1tbW1sA/wBbW1tbW1tbW1tbWwD/AFtbW1tbW1tbW1tbAP8AW1tbW1tbW1tbW1sA/wBcXFxcXFxcXFxcXAD/AAAAAAAAAAAAAAAAAP///////////////////w==",
    /* mount */ "//////8AAAAA////////////AAICAwMA/////////wACAgMDA10A////////AAIDAAADXQD///////8AAAAAAAAAAP//////AAICAgICAgICAP///wACAwMDAwMDAwAEAP//AAMDAwMDAwMDAAAA//8ABAQEAAAAAAAABQD//wADAAAABQUFBQUFBQD/AAAAAAAFBQUFBQUFAP//////AAAAAAAABQD//////////////wAA////////////////AP///w==",
    /* settings */ "//////8AAAAA/////////////wACAgD/////////AAD/AAIEAP8AAP////8AAgADBAQDAAIA//////8AAgQAAAQCAP///wAAAAMEAP//AAIDAAAAAAICBAD/////AAICAgAAAgQEAP////8AAgQEAAAAAAMEAP//AAIDAAAA////AAICAAACBAD//////wACAAMCAgMABAD/////AAD/AAIEAP8AAP////////8AAgQA/////////////wAAAAD//////w==",
    /* unmount */ "//////8AAAAA////////////AAICAwMA/////////wACAgMDA10A////////AAIDAAADXQD///////8AAAAAAAAAAP//////AAICAgICAgICAP///wACAwMDAwMAAwMEAP//AAMDAwMDAAADAwQA//8ABAQEBABaAAAAAAAA/wADAAAAWlpaWlpaWgD/AAAAAABaWlpaWlpaAP///////wBaAAAAAAAA/////////wAA/////////////////wD//////w==",
    /* flag_en */ "/////////////////////////////////////wAAAAAAAAAAAAAAAAAAAAIBAQECWloCAQEBAgAAAQICAQJaWgIBAgIBAAACAgICAlpaAgICAgIAAFpaWlpaWlpaWlpaWgAAWlpaWlpaWlpaWlpaAAACAgICAlpaAgICAgIAAAECAgECWloCAQICAQAAAgEBAQJaWgIBAQECAAAAAAAAAAAAAAAAAAAA/////////////////////////////////////w==",
    /* flag_ru */ "/////////////////////////////////////wAAAAAAAAAAAAAAAAAAAAICAgICAgICAgICAgAAAgICAgICAgICAgICAAABAQEBAQEBAQEBAQEAAAEBAQEBAQEBAQEBAQAAAQEBAQEBAQEBAQEBAABaWlpaWlpaWlpaWloAAFpaWlpaWlpaWlpaWgAAWlpaWlpaWlpaWlpaAAAAAAAAAAAAAAAAAAAA/////////////////////////////////////w=="
};
#endif
