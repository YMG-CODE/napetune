// Included in core2_bridge.cpp so the editor shares the existing settings store.
// Only apply() writes settings. USB callbacks post events for the UI thread.
namespace ConfigUI {
enum Screen { Home, List, Edit, Scan, Reset, Recovery };
enum Group { Nape, Keyboard, Buttons, System, Control, Groups };
enum Event { None, Prev, Next, Back, Accept, Page, Listen };
struct Section { const char* title; int first, count; };
constexpr Section sections[] = {
    {"NAPE PRO",0,9}, {"KEYBOARD",22,32}, {"BUTTONS",19,3},
    {"SYSTEM",12,7}, {"CONTROL",9,3}
};
constexpr int rows = 5;
Screen screen = Home;
int group = 0, cursor = 0, draft = 0;
uint32_t scanStart, lastMotion, resetStart;
bool armed, holding, multiple;
int motion;
uint32_t lastSample;
int idAt(int pos) {
    // PC SEND first, destructive reset last. Keep storage IDs unchanged.
    static constexpr int systemIds[]={18,12,13,14,16,17,15};
    return group==System ? systemIds[pos] : sections[group].first+pos;
}
int item() { return idAt(cursor); }
int count() { return sections[group].count; }

int current(int i) {
    if (i < 2) return nape_game_source_get_mouse_action(i);
    if (i < 7) return nape_game_source_get_key_action(i==2 ? 4 : i-3);
    if (i < 9) return nape_game_source_get_wheel_action(i-7);
    if (i < 12) return game_input_get_tuning(i-3);
    if (i == 12) return mecha_game_get_hybrid_render();
    if (i == 13) return mecha_game_get_autopilot();
    if (i == 14) return s_glass2AutoPauseEnabled;
    if (i == 18) return Ete::sendToPc;
    if (i >= 19) return Ete::mapping[i-19];
    return 0;
}
const char* value(int i,int v,char* buf) {
    if (i < 9) return actionName(v);
    if (i < 12) { snprintf(buf,12,"%d%%",v); return buf; }
    if (i == 12) return v ? "HYBRID" : "LINE";
    if (i == 15) return "CONFIRM...";
    if (i == 16 || i == 17) {
        const int status = nape_game_source_manual_recovery_action()==i-15 ?
            nape_game_source_manual_recovery_status() : 0;
        static const char* const labels[] = {"RUN...", "QUEUED", "INPUT CLEARED",
            "HOST OFF", "WAIT USB", "BUS READY", "FAILED / BUSY"};
        return status>=0 && status<7 ? labels[status] : "?";
    }
    if (i >= 19) return extraActionName(v);
    return v ? "ON" : "OFF";
}
void change(int d) {
    const int i=item();
    if (i<9) {
        const auto* a=i<7 ? s_configActions : s_wheelConfigActions;
        const int n=i<7 ? sizeof(s_configActions) : sizeof(s_wheelConfigActions);
        int k=0;
        while (k<n && a[k]!=draft) ++k;
        draft=a[(k+n+d)%n];
    } else if (i<12) {
        draft=constrain(draft+5*d,i==11?40:20,i==11?180:200);
    } else if (i<19) draft=!draft;
    else {
        int n=i<22 ? Ete::ButtonA : Ete::Count;
        draft=(draft+n+d)%n;
    }
}
void apply() {
    const int i=item();
    if (draft==current(i)) return;
    if (i<2) nape_game_source_set_mouse_action(i,draft);
    else if (i<7) nape_game_source_set_key_action(i==2?4:i-3,draft);
    else if (i<9) nape_game_source_set_wheel_action(i-7,draft);
    else if (i<12) game_input_set_tuning(i-3,draft);
    else if (i==12) mecha_game_set_hybrid_render(draft);
    else if (i==13) mecha_game_set_autopilot(draft);
    else if (i==14) s_glass2AutoPauseEnabled=draft;
    else if (i==18) Ete::sendToPc=draft;
    else if (i>=19) Ete::mapping[i-19]=draft;
    markConfigChanged();
}
void openItem() {
    draft=current(item());
    screen=item()==15 ? Reset : (item()==16 || item()==17) ? Recovery : Edit;
    holding=false;
}
void event(Event e) {
    if (!s_configActive || e==None) return;
    s_configDirty=true;
    motion=0;
    lastMotion=millis();
    if (e==Back) {
        if (screen==Home) { core2_config_toggle(); return; }
        screen=screen==List ? Home : List;
        if (screen==Home) cursor=0;
        holding=false;
        return;
    }
    if (screen==Home) {
        if (e==Accept) { cursor=0; screen=List; }
        else if (e==Prev || e==Next || e==Page) group=(group+Groups+(e==Prev?-1:1))%Groups;
    } else if (screen==List) {
        if (e==Accept) openItem();
        else if (e==Listen && group==Keyboard) {
            screen=Scan; scanStart=millis(); armed=multiple=false;
        } else if (e==Page) cursor=((cursor/rows+1)*rows>=count())?0:(cursor/rows+1)*rows;
        else if (e==Next || e==Prev) cursor=(cursor+count()+(e==Prev?-1:1))%count();
    } else if (screen==Edit) {
        if (e==Accept) { apply(); screen=List; }
        else if (e==Prev || e==Next || e==Page) change(e==Prev?-1:1);
    } else if (screen==Recovery && e==Accept) {
        nape_game_source_request_manual_recovery(item()-15);
        screen=List;
    }
}
void ball(int dy) {
    if (!s_configActive || !dy || screen==Scan || screen==Recovery || screen==Reset) return;
    uint32_t now=millis();
    if (now-lastMotion<170) return;
    if (now-lastSample>240 || (dy<0)!=(motion<0)) motion=0;
    lastSample=now;
    motion+=dy;
    if (abs(motion)>=24) {
        lastMotion=now;
        event(motion<0 ? Prev : Next);
    }
}
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
Event pending=None;
void post(Event e) {
    portENTER_CRITICAL(&mux);
    if (s_configActive && (pending==None || e==Back)) pending=e;
    portEXIT_CRITICAL(&mux);
}
Event take() {
    portENTER_CRITICAL(&mux);
    Event e=pending; pending=None;
    portEXIT_CRITICAL(&mux);
    return e;
}
void keyboard(uint32_t held, uint32_t edges, int wheel) {
    if (screen==Scan) {
        // Require a neutral report first. Enter, Esc and Tab are data here.
        if (Ete::pcState==Ete::PcState::Offline || Ete::pcState==Ete::PcState::Legacy) {
            armed=false; return;
        }
        if (!held) {
            if (!armed) { armed=true; s_configDirty=true; }
        } else if (armed && (held & (held-1))) {
            multiple=true; armed=false; s_configDirty=true;
        } else if (armed && edges) {
            cursor=__builtin_ctz(edges);
            lastMotion=millis();
            openItem();
            s_configDirty=true;
        }
        return;
    }
    if (edges & ((1u<<15)|(1u<<5)|(1u<<23))) event(Back);
    else if (edges & ((1u<<2)|(1u<<1)|(1u<<26))) event(Accept);
    else if (edges & (1u<<19)) event(group==Keyboard && screen==List ? Listen : Page);
    else if (edges & (1u<<30)) event(Page);
    else if (edges & ((1u<<17)|(1u<<25))) event(Prev);
    else if (edges & ((1u<<21)|(1u<<29))) event(Next);
    else if (wheel) event(wheel>0?Next:Prev);
}

// Same rectangles drive painting and hit testing.
struct Box {
    int x,y,w,h;
    bool has(int px,int py) const { return px>=x && py>=y && px<x+w && py<y+h; }
};
constexpr Box tiles[]={{8,36,149,48},{163,36,149,48},{8,90,149,48},
                       {163,90,149,48},{8,144,304,48}};
constexpr Box scanBox={150,2,100,29}, minusBox={8,99,54,58}, plusBox={258,99,54,58};
constexpr Box restoreBox={76,117,168,62};
Box rowBox(int r) { return {8,35+r*32,304,30}; }
void textAt(int x,int y,const char* label,uint16_t fg=WHITE,int size=1) {
    auto& lcd=M5.Display;
    lcd.setTextDatum(middle_center);
    lcd.setTextSize(size); lcd.setTextColor(fg);
    lcd.drawString(label,x,y);
    lcd.setTextDatum(top_left);
}
void box(Box b,const char* title,bool on=false,int size=1) {
    auto& lcd=M5.Display;
    lcd.fillRect(b.x,b.y,b.w,b.h,on?NAVY:BLACK);
    lcd.drawRect(b.x,b.y,b.w,b.h,on?CYAN:DARKGREY);
    textAt(b.x+b.w/2,b.y+b.h/2,title,on?CYAN:WHITE,size);
}
const char* pcStatus() {
    switch(Ete::pcState) {
        case Ete::PcState::Muted: return "PC NOW: MUTED";
        case Ete::PcState::Sending: return "PC NOW: ON";
        case Ete::PcState::Legacy: return "CHECK KEYBOARD UF2";
        default: return "UART OFFLINE";
    }
}
void draw() {
    auto& lcd=M5.Display;
    lcd.fillScreen(BLACK);
    lcd.setFont(&fonts::Font0);
    const bool list=screen==List, home=screen==Home, edit=screen==Edit;
    const int i=item();
    char buf[12], tmp[36];
    const char* old=value(i,current(i),buf);
    char draftBuf[12];
    const char* proposed=edit ? value(i,draft,draftBuf) : "";
    const char* title=home?"CONFIG":sections[group].title;
    textAt(72,16,title,CYAN,2);
    if (home) {
        for(int k=0;k<Groups;++k) box(tiles[k],sections[k].title,k==group,2);
    } else if (list) {
        if (group==Keyboard) box(scanBox,"KEY SCAN",true);
        snprintf(tmp,sizeof(tmp),"%d/%d",cursor/rows+1,(count()+rows-1)/rows);
        textAt(274,16,tmp);
        for(int r=0;r<rows;++r) {
            int pos=cursor/rows*rows+r;
            if(pos>=count()) break;
            int id=idAt(pos);
            Box b=rowBox(r);
            bool on=cursor==pos;
            lcd.fillRect(b.x,b.y,b.w,b.h,on?NAVY:BLACK);
            lcd.drawRect(b.x,b.y,b.w,b.h,on?CYAN:DARKGREY);
            const char* key=configItemName(id);
            const char* val=value(id,current(id),tmp);
            textAt(79,b.y+15,key,on?CYAN:LIGHTGREY,strlen(key)<=10?2:1);
            textAt(228,b.y+15,val,on?YELLOW:WHITE,strlen(val)<=12?2:1);
        }
    } else if (screen==Scan) {
        textAt(160,56,"KEY SCAN",YELLOW,2);
        textAt(160,88,pcStatus(),CYAN);
        const bool linked=Ete::pcState==Ete::PcState::Muted || Ete::pcState==Ete::PcState::Sending;
        textAt(160,118,!linked?"CHECK CONNECTION":armed?"PRESS ONE KEY":"RELEASE ALL KEYS",WHITE,2);
        textAt(160,150,Ete::pcState==Ete::PcState::Sending?"WARNING: KEY ALSO GOES TO PC":
               multiple?"ONE KEY ONLY - RETRY":"32 UART INPUTS / 15 SEC");
        textAt(160,177,"ESC / ENTER / TAB CAN ALSO BE SCANNED",LIGHTGREY);
    } else if (screen==Reset) {
        textAt(160,56,"RESET ALL SETTINGS?",YELLOW,2);
        textAt(160,91,"REPLACES ALL MAPPINGS AND OPTIONS");
        box(restoreBox,holding?"HOLD...":"HOLD 1.5s",true,2);
    } else if (screen==Recovery) {
        textAt(160,78,configItemName(i),YELLOW,2);
        textAt(160,125,"RUN THIS ACTION?",WHITE,2);
    } else {
        textAt(160,49,configItemName(i),YELLOW,2);
        snprintf(tmp,sizeof(tmp),"CURRENT: %s",old);
        textAt(160,79,tmp,LIGHTGREY);
        box(minusBox,"<",true,2); box(plusBox,">",true,2);
        textAt(160,128,proposed,WHITE,2);
        textAt(160,180,i==18?pcStatus():"CHANGE WITH ARROWS / WHEEL",CYAN);
    }
    const char* mid=home?"OPEN":list?"EDIT":edit?"APPLY":screen==Recovery?"RUN":"";
    const char* last=list && count()>rows?"PAGE":(home||list||edit)?"NEXT":"";
    box({4,201,98,36},home?"CLOSE":list?"BACK":"CANCEL");
    if (*mid) box({111,201,98,36},mid,true);
    if (*last) box({218,201,98,36},last);
    core2_draw_battery_indicator();
    Guide info={};
    auto line=[&](int n,const char* str){ strlcpy(info.lines[n],str,sizeof(info.lines[n])); };
    line(0,title);
    if (edit) {
        line(1,configItemName(i));
        snprintf(info.lines[2],22,"OLD: %s",old);
        snprintf(info.lines[3],22,"NEW: %s",proposed);
        line(4,"M1:APPLY  M2:CANCEL");
    } else if (screen==Scan) {
        line(1,"KEY SCAN"); line(2,pcStatus());
        line(3,armed?"PRESS ONE KEY":"WAIT FOR INPUT"); line(4,"TAP CANCEL TO EXIT");
    } else if (screen==Reset || screen==Recovery) {
        line(1,configItemName(i)); line(2,screen==Reset?"HOLD ON LCD 1.5s":"M1:RUN"); line(4,"M2:CANCEL");
    } else {
        line(1,home?sections[group].title:configItemName(i));
        line(2,home?"BALL / WHEEL: MOVE":old);
        line(3,home?"M1:OPEN   M2:CLOSE":"M1:EDIT   M2:BACK");
        line(4,list && group==Keyboard?"TAB:SCAN   V:PAGE":"A:BACK B:OK C:NEXT");
    }
    portENTER_CRITICAL(&guideMux);
    guide=info;
    portEXIT_CRITICAL(&guideMux);
}

void tap(int x,int y) {
    if (y>=200) {
        if (x>=4 && x<102) event(Back);
        else if (x>=111 && x<209) event(Accept);
        else if (x>=218 && x<316) event(screen==List && count()>rows ? Page : Next);
    } else if (screen==Home) {
        for(int k=0;k<Groups;++k) if (tiles[k].has(x,y)) {
            group=k; event(Accept); break;
        }
    } else if (screen==List) {
        if (group==Keyboard && scanBox.has(x,y)) { event(Listen); return; }
        for(int r=0;r<rows;++r) if (rowBox(r).has(x,y)) {
            int pos=cursor/rows*rows+r;
            if (pos<count()) { cursor=pos; s_configDirty=true; }
            break;
        }
    } else if (screen==Edit) {
        if (minusBox.has(x,y)) event(Prev);
        if (plusBox.has(x,y)) event(Next);
    }
}
bool tracking, ignore;
void touch(bool down,int x,int y) {
    static int sx,sy;
    static Screen start;
    if (down) {
        if (!tracking) {
            tracking=true; sx=x; sy=y; start=screen;
            if (!ignore && screen==Reset && restoreBox.has(x,y)) {
                holding=true; resetStart=millis(); s_configDirty=true;
            }
        }
        if (screen!=start || abs(x-sx)>12 || abs(y-sy)>12 ||
            (holding && !restoreBox.has(x,y))) ignore=true;
        if (ignore && holding) { holding=false; s_configDirty=true; }
        if (holding && millis()-resetStart>=1500) {
            resetConfigDefaults();
            holding=false; ignore=true; screen=Home; cursor=0;
        }
    } else {
        if (tracking && !ignore && screen==start) tap(sx,sy);
        if (holding) s_configDirty=true;
        holding=tracking=ignore=false;
    }
}
} // namespace ConfigUI

static void drawConfigScreen() { ConfigUI::draw(); }

extern "C" int core2_config_is_active(void) { return s_configActive; }
extern "C" void core2_config_toggle(void) {
    using namespace ConfigUI;
    s_configActive=!s_configActive;
    s_configDirty=true;
    take();
    game_input_clear_nape();
    if (s_configActive) {
        screen=Home; group=cursor=motion=0;
        tracking=holding=false;
        ignore=M5.Touch.getCount()>0;
        lastMotion=millis();
        s_configNapeButtons=0;
        nape_game_source_request_orientation();
    }
}
extern "C" void core2_config_contact(int down,int x,int y) {
    ConfigUI::touch(down,x,y);
}
extern "C" void core2_config_nape_wheel(int steps) {
    if (steps) ConfigUI::post(steps>0?ConfigUI::Next:ConfigUI::Prev);
}
extern "C" void core2_config_nape_buttons(uint8_t buttons) {
    uint8_t edges=buttons & ~s_configNapeButtons;
    s_configNapeButtons=buttons;
    if (edges&2) ConfigUI::post(ConfigUI::Back);
    else if (edges&1) ConfigUI::post(ConfigUI::Accept);
}
extern "C" void core2_config_ball(int dy) { ConfigUI::ball(dy); }
void Ete::configKeys(uint32_t held,uint32_t edges,int wheel) {
    ConfigUI::keyboard(held,edges,wheel);
}
