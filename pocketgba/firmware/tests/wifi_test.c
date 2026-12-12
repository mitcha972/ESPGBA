#include "test_sdk.h"
char *strchr(const char *s, int c);
#include "../main/wifi_profiles.c"
#include "../main/ui.c"
#include "../main/keyboard.c"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
#define A BUTTON_BIT(APP_BUTTON_A)
void *memcpy(void *dst, const void *src, size_t n) { uint8_t *d=dst; const uint8_t *s=src; for(size_t i=0;i<n;i++)d[i]=s[i];return dst; }
void *memset(void *dst, int c, size_t n) { uint8_t *d=dst;for(size_t i=0;i<n;i++)d[i]=c;return dst; }
size_t strlen(const char *s) { size_t n=0;while(s[n])n++;return n; }
size_t strnlen(const char *s,size_t max) { size_t n=0;while(n<max&&s[n])n++;return n; }
int strcmp(const char *a,const char *b) { while(*a&&*a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b; }
int memcmp(const void *a,const void *b,size_t n) { const uint8_t *x=a,*y=b;for(size_t i=0;i<n;i++)if(x[i]!=y[i])return x[i]-y[i];return 0; }
char *strchr(const char *s,int c) { do{if(*s==(char)c)return (char *)s;}while(*s++);return NULL; }
uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *data,uint32_t n) { return crc; }
static uint16_t frame[480 * 320 + 2];
static void select_key(keyboard_t *k,unsigned row,unsigned col) { k->row=row;k->column=col;keyboard_press(k,A); }
#ifdef _WIN32
__declspec(dllexport)
#endif
const uint16_t *keyboard_preview(unsigned page)
{
    keyboard_t k;keyboard_init(&k,true,63);k.page=page%3;k.row=4;k.column=page%3;
    memcpy(k.text,"Example123!",12);
    keyboard_draw(&k,frame+1,"WI-FI PASSWORD","ExampleNetwork","Choose abc, ABC or #+= / select OK when ready");
    return frame+1;
}
int run_test_case(int test)
{
    wifi_profiles_t p={.version=WIFI_PROFILE_VERSION};
    wifi_profile_t one={.ssid="Home",.password="Password123!"};
    keyboard_t k;keyboard_init(&k,true,63);
    switch(test) {
    case 0: {
        CHECK(wifi_credentials_valid("ExampleNetwork","12345678"));
        CHECK(wifi_credentials_valid("Open network",""));
        CHECK(!wifi_credentials_valid("","12345678")&&!wifi_credentials_valid("Home","1234567"));
        CHECK(!wifi_credentials_valid("bad\nSSID","12345678")&&!wifi_credentials_valid("Home","bad\npass"));
        char s[34],pass[65];memset(s,'s',32);s[32]=0;memset(pass,'p',63);pass[63]=0;
        CHECK(wifi_credentials_valid(s,pass));s[32]='x';s[33]=0;CHECK(!wifi_credentials_valid(s,pass));
        s[32]=0;pass[63]='x';pass[64]=0;CHECK(!wifi_credentials_valid(s,pass));break;
    }
    case 1:
        CHECK(wifi_profiles_valid(&p));p.version=99;CHECK(!wifi_profiles_valid(&p));p.version=WIFI_PROFILE_VERSION;
        p.count=5;CHECK(!wifi_profiles_valid(&p));p.count=1;memset(&p.items[0],255,sizeof(one));CHECK(!wifi_profiles_valid(&p));
        p.items[0]=one;p.items[1]=one;p.count=2;CHECK(!wifi_profiles_valid(&p));break;
    case 2: {
        for(unsigned i=0;i<4;i++){one.ssid[0]='A'+i;CHECK(wifi_profiles_put(&p,&one));}
        CHECK(p.count==4&&p.items[0].ssid[0]=='D'&&p.items[3].ssid[0]=='A');
        wifi_profiles_t before=p;one.ssid[0]='E';CHECK(!wifi_profiles_put(&p,&one));CHECK(!memcmp(&before,&p,sizeof(p)));break;
    }
    case 3:
        CHECK(wifi_profiles_put(&p,&one));one.ssid[0]='h';CHECK(wifi_profiles_put(&p,&one));CHECK(p.count==2);
        one.ssid[0]='H';memcpy(one.password,"Updated123!",12);CHECK(wifi_profiles_put(&p,&one));
        CHECK(p.count==2&&!strcmp(p.items[0].password,"Updated123!"));
        CHECK(wifi_profiles_put(&p,&p.items[1]));CHECK(p.items[0].ssid[0]=='h');break;
    case 4:
        CHECK(wifi_profiles_put(&p,&one));one.ssid[0]='B';CHECK(wifi_profiles_put(&p,&one));
        CHECK(wifi_profiles_remove(&p,0));CHECK(p.count==1&&p.items[0].ssid[0]=='H');
        for(unsigned i=0;i<sizeof(one);i++)CHECK(!((uint8_t *)&p.items[1])[i]);
        CHECK(!wifi_profiles_remove(&p,1));CHECK(wifi_profiles_remove(&p,0));CHECK(!p.count);break;
    case 5: {
        bool available[127]={0};available[' ']=true;
        for(unsigned page=0;page<3;page++){k.page=page;for(unsigned row=0;row<4;row++)for(unsigned col=0;col<10;col++){
            char c[2];const char *label=keyboard_key_label(&k,row,col,c);CHECK(label[0]>=32&&label[0]<127);available[(unsigned char)label[0]]=true;
        }}
        for(unsigned c=32;c<127;c++)CHECK(available[c]);
        k.page=0;char c[2];CHECK(!strcmp(keyboard_key_label(&k,1,0,c),"q"));
        k.page=1;CHECK(!strcmp(keyboard_key_label(&k,1,0,c),"Q"));break;
    }
    case 6:
        select_key(&k,4,0);select_key(&k,1,0);select_key(&k,4,1);select_key(&k,1,0);
        select_key(&k,4,2);select_key(&k,0,0);select_key(&k,4,3);CHECK(!strcmp(k.text,"qQ! "));
        select_key(&k,4,4);CHECK(!strcmp(k.text,"qQ!"));
        k.row=5;k.column=0;CHECK(k.visible);keyboard_press(&k,A);CHECK(!k.visible);
        k.column=2;CHECK(keyboard_press(&k,A)==KEYBOARD_OK);
        k.column=1;CHECK(keyboard_press(&k,A)==KEYBOARD_CANCEL);break;
    case 7:
        keyboard_init(&k,false,32);for(unsigned i=0;i<100;i++)keyboard_press(&k,A);CHECK(strlen(k.text)==32);
        keyboard_init(&k,true,1000);for(unsigned i=0;i<100;i++)keyboard_press(&k,A);CHECK(strlen(k.text)==63);
        for(unsigned i=0;i<100;i++)select_key(&k,4,4);CHECK(!k.text[0]);break;
    case 8: {
        unsigned value=12345;
        for(unsigned i=0;i<10000;i++) {
            value=value*1664525u+1013904223u;
            unsigned bit=(value>>29)%4;unsigned keys[]={APP_BUTTON_UP,APP_BUTTON_DOWN,APP_BUTTON_LEFT,APP_BUTTON_RIGHT};
            keyboard_press(&k,BUTTON_BIT(keys[bit]));
            CHECK(k.row<6&&k.column<columns[k.row]);char c[2];CHECK(*keyboard_key_label(&k,k.row,k.column,c));
        }break;
    }
    case 9:
        for(unsigned c=32;c<127;c++) {
            const char *found=strchr(symbols,c);CHECK(found);
            unsigned ink=0;for(unsigned r=0;r<7;r++)ink|=glyphs[found-symbols][r];CHECK(c==' '||ink);
        }
        CHECK(memcmp(glyphs[strchr(symbols,'q')-symbols],glyphs[strchr(symbols,'Q')-symbols],7));
        frame[0]=frame[480*320+1]=0xa55a;
        for(unsigned page=0;page<3;page++){keyboard_preview(page);CHECK(frame[0]==0xa55a&&frame[480*320+1]==0xa55a);}break;
    default:return __LINE__;
    }
    return 0;
}
