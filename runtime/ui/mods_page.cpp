#include "mods_page.h"
#include "imgui.h"
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern "C" {
#include "mods.h"
#include "mod_settings.h"
#include "mod_page.h"
#include "mod_data_pages.h"
#include "mod_library.h"
#include "romfs_mods.h"
#include "mod_whole.h"
#include "mod_in_play.h"
#include "bdat_merge.h"
#include "map_overlay.h"
#include "mod_ids.h"
#include "mod_catalog.h"
#include "mod_status.h"
#include "ui_text.h"
#include "platform/platform.h"
// host.h is C only: the one the page needs, as declared there
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}
#include "test_hooks.h"
#include "imgui_internal.h"   // SetFocusID, NavMoveRequestCancel
#include "ui/option_rows.h"   // opt_section: the menu's section heading
#include "ui/catalog_mods_off.h"   // the last rows: back to the last good setup, Restart without mods
#include "ui/catalog_window.h" // the launch pad at the top of the page
#include "ui/catalog_page.h"   // a Lua mod's menu entry opens its page
#include "ui/catalog_folder.h"   // the mods folder: its path, Open, Look for new mods
#include "ui/catalog_restart.h" // the restart bar above it
#include "ui/menu_look.h"       // the rows' plates
#include "ui/order_carry.h"     // a mod picked up
#ifdef XCX_MOD_UI_TESTING
static char mods_opened[65];   // the mod a registered entry's request last opened in the catalog (mods_page_select)
// the Mod priority section as drawn (tests/mods_priority_check.cpp): each line and how it looks (P a priority row,
// H the merges' heading, R the restart line, O left out, Y caveat, G grey, N a summary; W
// merging, X the next start's heading, then its lines as above, Z none to merge, S the start-up lines' heading,
// D a mod's own lines under its row, E none for it, U Revert to the start-up list, L a row's
// unmet requirement, B what the order means, K the merges' finer points, folded), T a row's note), the rows by place, and the buttons on
// the row under the mouse (Top, Bottom, Turn off)
static char prio_lines[160][340],prio_tag[160];static int prio_count;
static ImVec2 prio_row_low[2*ROMFS_MODS_MAX],prio_row_high[2*ROMFS_MODS_MAX];static ImGuiID prio_row_id[2*ROMFS_MODS_MAX];
static ImVec2 prio_button_low[3],prio_button_high[3];static int prio_button_row=-1;
static ImVec2 prio_copy_low,prio_copy_high;   // the dragged mod's copy under the mouse
static ImVec2 prio_undo_low,prio_undo_high;
static ImGuiID prio_undo_id;
static ImVec2 prio_more_low,prio_more_high;
static ImVec2 prio_tag_low[32],prio_tag_high[32];static ImGuiID prio_tag_id[32];   // the rows' notes, which open their lines (D)
static void prio_line(char tag,const char *text){if(prio_count<160){prio_tag[prio_count]=tag;snprintf(prio_lines[prio_count++],sizeof prio_lines[0],"%s",text);}}
#define PRIO_LINE(tag,text) prio_line(tag,text)
#else
#define PRIO_LINE(tag,text) ((void)0)
#endif
// Up or Down pressed (held, it repeats as ImGui's own moves do: repeat).
static bool nav_vertical(bool down,bool repeat=true) {   // held, it repeats as ImGui's own moves do (repeat)
    return down?ImGui::IsKeyPressed(ImGuiKey_DownArrow,repeat)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown,repeat)||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown,repeat)
              :ImGui::IsKeyPressed(ImGuiKey_UpArrow,repeat)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp,repeat)||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp,repeat);
}

static bool starts_in_play(const char *id) {
    const char *root=romfs_mods_dir();char dir[4300];
    return root&&snprintf(dir,sizeof dir,"%s/%s",root,id)<(int)sizeof dir&&mod_in_play(dir);
}

// An enabled game-file mod left out (romfs_mods_unmet: as the file map decided), for its requirements or for a
// number or key it gives something it adds: the line to show greyed, or NULL. Asked again when the mods change (a capability
// switched, a mod updated or turned on) and once a second.
// *red: a mod that is all or nothing, or made for other game versions (runtime/mod_whole.c): the player's switch is
// on and the mod does nothing, which a game update can bring about with no change of theirs, so it stands out.
static const char *needs_of(const char *id,bool *red) {
    enum{ROWS=2*ROMFS_MODS_MAX};
    static char ids[ROWS][65],line[ROWS][ROMFS_MOD_WHY+400];static bool reds[ROWS];static int n;static double next;static uint32_t gen;
    double now=ImGui::GetTime();uint32_t g=romfs_mods_generation();
    if(now>=next||g!=gen||n>=ROWS){n=0;next=now+1.0;gen=g;}   // full: read again (more mods than rows shown at once)
    for(int i=0;i<n;++i)if(!strcmp(ids[i],id)){*red=reds[i];return line[i][0]?line[i]:nullptr;}
    char why[ROMFS_MOD_WHY];int unmet=romfs_mods_unmet(id,why,sizeof why);
    snprintf(ids[n],sizeof ids[n],"%s",id);
    reds[n]=romfs_mods_not_applied(unmet);*red=reds[n];
    if(unmet==2)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_NEEDS_BAD));
    else if(unmet==ROMFS_MOD_UNFIT)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NOT_APPLIED),why);
    else if(unmet==ROMFS_MOD_VARIANTS)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_VARIANTS_BAD),why);
    else if(unmet==ROMFS_MOD_OVER)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_OVER),ROMFS_MODS_MAX);
    else if(unmet==ROMFS_MOD_VERSION&&why[0])snprintf(line[n],sizeof line[n],menu_text(UI_MODS_WRONG_VERSION),why,mod_whole_game_version());
    else if(unmet==ROMFS_MOD_VERSION)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_VERSIONS_BAD));
    else if(unmet==ROMFS_MOD_NUMBERED)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NUMBERED),why);
    else if(RomfsMaking make;unmet==ROMFS_MOD_BUILDING&&romfs_mods_making(id,&make)&&!make.made)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_MAKING),make.done,make.total);
    else if(unmet==ROMFS_MOD_BUILDING)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_BUILDING));
    else if(unmet==ROMFS_MOD_READY)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_READY));
    else if(unmet==ROMFS_MOD_ROOM)snprintf(line[n],sizeof line[n],"%s",menu_text(starts_in_play(id)?UI_MODS_ROOM:UI_MODS_READY));
    else if(unmet==ROMFS_MOD_UNBUILT)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_UNBUILT),why);
    else if(unmet)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NEEDS),why);
    else line[n][0]=0;
    return line[n++][0]?line[n-1]:nullptr;
}

// A Lua mod's registered menu entry (docs/mods/03-menu-registration.md; ui/menu.cpp registered_route) asks for its page:
// that is the mod's page in the mod catalog, opened by mods_page once the catalog's rows list the mod.
static char requested_owner[65];static double requested_until;
void mods_page_select(const char *owner,const char *page){(void)page;snprintf(requested_owner,sizeof requested_owner,"%s",owner);requested_until=0;}
// The catalog's row of the requested mod: open its page (the catalog window over the F1 menu). The rows may not be built
// yet on the menu's first frame (cat_refresh publishes them): the request waits for up to two seconds, then lapses and
// the player stays on F1 > Mods.
static void open_requested() {
    if(!requested_owner[0])return;
    if(!requested_until)requested_until=ImGui::GetTime()+2.0;
    const int row=cat_find(requested_owner);
    if(row>=0){
        catalog_window_show();catalog_page_open(row);
        rt_log("mods: %s's menu entry opened its catalog page",requested_owner);
#ifdef XCX_MOD_UI_TESTING
        snprintf(mods_opened,sizeof mods_opened,"%s",requested_owner);
#endif
        requested_owner[0]=0;
    }else if(ImGui::GetTime()>requested_until){
        rt_log("mods: %s's menu entry: no catalog row for it, staying on F1 > Mods",requested_owner);
        requested_owner[0]=0;
    }
}

// ---- the merges' lines in plain words
// The merges (runtime/bdat_merge_serve.c) speak to mod authors: English, the file's path first, a mod by the name in its
// library.ini or its folder's id. This page is for players, so it says the same in the menu's language, with the names
// the catalog shows. A line it doesn't know keeps its words and gets the names. The reports on disk stay as they are.
struct ModNames{std::string id,label,shown;};   // label: what the merges call it (label_of there)
static std::vector<ModNames> mod_names;

// The name in mods/<id>/library.ini, as label_of reads it; the id when there is none.
static std::string merge_label(const char *id) {
    const char *dir=romfs_mods_dir();
    if(!dir)return id;
    const std::string path=std::string(dir)+"/"+id+"/library.ini";
    uint64_t n=0;char *raw=(char *)plat_file_read(path.c_str(),&n);
    if(!raw)return id;
    const std::string text(raw,(size_t)n);free(raw);
    const char *const space=" \t\r";
    for(size_t at=0;at<text.size();){
        size_t end=text.find('\n',at);if(end==std::string::npos)end=text.size();
        const std::string line=text.substr(at,end-at);at=end+1;
        const size_t eq=line.find('='),k=line.find_first_not_of(space);
        if(eq==std::string::npos||k==std::string::npos||line.compare(k,4,"name")||
           line.find_first_not_of(space,k+4)!=eq)continue;
        const size_t v=line.find_first_not_of(space,eq+1);
        return v==std::string::npos?std::string(id):line.substr(v,line.find_last_not_of(space)-v+1);
    }
    return id;
}

// A mod's name here: the catalog's, as its other tabs have it; else the library's, else the id.
static void name_of(const ModLibView &v,const char *id,char *out,size_t cap) {
    if(cat_mod_name(id,out,cap))return;
    const char *name=id;
    for(int k=0;k<v.count;++k)if(!strcmp(v.rows[k].id,id)&&v.rows[k].name[0])name=v.rows[k].name;
    snprintf(out,cap,"%s",name);
}

// Reads the installed mods' names again once the library, the catalog's rows or the menu's language changed: not while
// a download runs, which changes the view with every chunk.
static void names_update(const ModLibView &v,bool idle) {
    static uint64_t lib=~0ull,cat=~0ull;static const char *lang;
    if((lib==v.generation&&cat==cat_generation()&&lang==menu_lang())||(!idle&&!mod_names.empty()))return;
    lib=v.generation;cat=cat_generation();lang=menu_lang();mod_names.clear();
    for(int k=0;k<v.count;++k)if(v.rows[k].installed){
        char name[CAT_NAME+CAT_LABEL+2];name_of(v,v.rows[k].id,name,sizeof name);
        mod_names.push_back({v.rows[k].id,merge_label(v.rows[k].id),name});
    }
}

static bool word_char(const char *c) {   // c is inside a word: a dot or colon only when more follows without a space
    return ((unsigned char)*c>=0x80)||(*c>='0'&&*c<='9')||((*c|32)>='a'&&(*c|32)<='z')||*c=='_'||*c=='-'||*c=='/'||*c=='\\'||
           ((*c=='.'||*c==':')&&c[1]&&c[1]!=' ');
}

// The mod whose name in the merges s starts with (the longest one, as a label may start with another), and that name's
// length: by its label, by "<label> (<id>)" (the merges' way to tell two mods of one name apart), or by its id.
static const ModNames *mod_at(const char *s,size_t *len) {
    const ModNames *best=nullptr;*len=0;
    for(const ModNames &m:mod_names){
        const std::string both=m.label+" ("+m.id+")";
        for(const std::string *t:{&both,&m.label,&m.id})
            if(t->size()>*len&&!strncmp(s,t->c_str(),t->size())&&!word_char(s+t->size())){best=&m;*len=t->size();}
    }
    // two mods of one name, not told apart: neither's own name would be sure
    if(best&&best->id.size()!=*len&&best->label.size()==*len)
        for(const ModNames &m:mod_names)if(&m!=best&&m.label==best->label&&m.shown!=best->shown){*len=0;return nullptr;}
    return best;
}

// The line with every mod in it by its name here. An id that is a plain word ("feats") could be just that word, so
// inside a sentence it counts only where a name must stand: before "'s", ":" or a comma, or at the end.
static std::string with_names(const char *s) {
    std::string out;
    for(const char *c=s;*c;){
        size_t len=0;const ModNames *m=c==s||!word_char(c-1)?mod_at(c,&len):nullptr;
        if(m){
            bool plain=true;for(size_t i=0;i<len;++i)plain&=c[i]>='a'&&c[i]<='z';
            const char *e=c+len;
            if(plain&&*e&&*e!=':'&&*e!=','&&strncmp(e,"'s",2))m=nullptr;
        }
        if(m){out+=m->shown;c+=len;}else out+=*c++;
    }
    return out;
}

// A menu text with its values in (every use passes what the text of all three languages takes).
static std::string say(int id,...) {
    char line[700];va_list ap;va_start(ap,id);vsnprintf(line,sizeof line,menu_text((UiTextId)id),ap);va_end(ap);return line;
}

// The number right before what in s ("4" of "..., 4 settled by priority"), or -1.
static int number_before(const std::string &s,const char *what) {
    size_t e=s.find(what);if(e==std::string::npos)return -1;
    size_t b=e;while(b&&s[b-1]>='0'&&s[b-1]<='9')--b;
    return b==e?-1:atoi(s.c_str()+b);
}

static bool cut_end(std::string &s,const char *end) {   // s without end, when it ends with it
    const size_t n=strlen(end);
    if(s.size()<n||s.compare(s.size()-n,n,end))return false;
    s.resize(s.size()-n);return true;
}

// What a merged file holds, for a player: the game's data, its texts, the things placed in a zone, the region map.
static std::string file_name(const std::string &key) {
    if(key==BDAT_RASTER_KEY)return menu_text(UI_CAT_ORDER_FILE_MAP);
    if(!key.compare(0,8,"gimmick/"))return menu_text(UI_CAT_ORDER_FILE_PLACED);
    std::string base=key.substr(key.rfind('/')+1);base.resize(base.find('.')==std::string::npos?base.size():base.find('.'));
    if(base.size()>3&&!base.compare(base.size()-3,3,"_ms"))return menu_text(UI_CAT_ORDER_FILE_TEXT);
    return base=="common"?std::string(menu_text(UI_CAT_ORDER_FILE_DATA)):base;
}

// A line of the merges' status or of one mod's own (bdat_merge.h): "<file>: <summary>" or "<file>: <event>: <mod>: ...".
static std::string plain_line(const char *line) {
    const char *colon=strstr(line,": ");
    if(!colon)return with_names(line);
    const std::string file=file_name(std::string(line,colon));
    std::string rest=colon+2;cut_end(rest," (as before)");
    static const struct{const char *head;int kind;} events[]={{"left out: ",1},{"caveat: ",2},{"adds nothing: ",3},{"partly alike: ",4},{"raster: ",5}};
    for(const auto &e:events){
        const size_t h=strlen(e.head);
        if(rest.compare(0,h,e.head))continue;
        size_t len=0;const ModNames *m=mod_at(rest.c_str()+h,&len);
        if(!m||rest.compare(h+len,2,": "))break;
        const std::string what=rest.substr(h+len+2),said=with_names(what.c_str());
        const char *name=m->shown.c_str(),*f=file.c_str();
        if(e.kind==1)return say(UI_CAT_ORDER_LEFT,name,f,said.c_str());
        if(e.kind==2)return say(UI_CAT_ORDER_NOTE,name,f,said.c_str());
        const size_t in=said.find(" the same in ");
        const std::string who=in==std::string::npos?"":said.substr(in+13);
        int alike=0,of=0;
        if(e.kind==3&&!who.empty())return say(UI_CAT_ORDER_NOTHING,name,f,who.c_str());
        if(e.kind==4&&!who.empty()&&sscanf(what.c_str(),"%d of the %d",&alike,&of)==2)return say(UI_CAT_ORDER_ALIKE,name,f,alike,of,who.c_str());
        if(e.kind==5&&sscanf(what.c_str(),"%d cell",&alike)==1)return say(UI_CAT_ORDER_CELLS,name,f,alike);
        break;
    }
    int n=number_before(rest," mods merged");
    if(n<0)n=number_before(rest," mods painted on");
    if(n<0)n=number_before(rest," mod painted on");
    if(n<0&&!rest.compare(0,14,"combined from "))n=atoi(rest.c_str()+14);
    if(n>=0){
        std::string out=n==1?say(UI_CAT_ORDER_MERGED_ONE,file.c_str()):say(UI_CAT_ORDER_MERGED,file.c_str(),n);
        const int won=number_before(rest," settled by priority");int left=number_before(rest," change left out");
        if(left<0)left=number_before(rest," changes left out");
        int notes=number_before(rest," caveat"),none=number_before(rest," mod adding nothing");
        if(none<0)none=number_before(rest," mods adding nothing");
        if(won==0&&left==0)out+=std::string(", ")+menu_text(UI_CAT_ORDER_NO_CLASH);
        if(won>0)out+=", "+say(UI_CAT_ORDER_WON,won);
        if(left>0)out+=", "+say(UI_CAT_ORDER_TAG_LEFT,left);
        if(notes>0)out+=", "+say(UI_CAT_ORDER_TAG_NOTES,notes);
        if(none>0)out+=", "+say(UI_CAT_ORDER_NONE,none);
        return out;
    }
    if((n=number_before(rest," more in the report"))>=0)return say(UI_CAT_ORDER_MORE,file.c_str(),n);
    // one mod's copy or tables
    std::string who=rest;
    if(cut_end(who," (no other mod changes this file)")){
        n=number_before(who," left out");
        const size_t t=who.rfind("'s tables put in");
        if(t!=std::string::npos){
            who.resize(t);who=with_names(who.c_str());
            std::string out=say(UI_CAT_ORDER_ONE,file.c_str(),who.c_str());
            if(n>0)out+=", "+say(UI_CAT_ORDER_TAG_LEFT,n);
            return out;
        }
    }
    if(!who.compare(0,5,"only ")&&cut_end(who,"'s copy is used (the other mods' copies can't be)"))
        return say(UI_CAT_ORDER_COPY,file.c_str(),with_names(who.c_str()+5).c_str());
    if(cut_end(who,"'s whole copy is used (it has another list of tables)"))
        return say(UI_CAT_ORDER_WHOLE,file.c_str(),with_names(who.c_str()).c_str());
    // "not merged (<why>); <mod>'s whole file is used" or "...; the game's own copy is used"
    if(!who.compare(0,12,"not merged (")){
        const size_t end=who.rfind("); ");
        if(end!=std::string::npos){
            const std::string why=with_names(who.substr(12,end-12).c_str());
            std::string used=who.substr(end+3);
            if(used=="the game's own copy is used")return say(UI_CAT_ORDER_FAIL_GAME,file.c_str(),why.c_str());
            if(cut_end(used,"'s whole file is used"))return say(UI_CAT_ORDER_FAIL_MOD,file.c_str(),with_names(used.c_str()).c_str(),why.c_str());
        }
    }
    return file+": "+with_names(rest.c_str());
}

// A row's tag (bdat_merge_mod_tag: "common: 2 left out, 1 caveat; common_ms: 1/7 tables alike"), its files' counts
// added up; as it came when a part of it isn't known.
static std::string plain_tag(const char *tag) {
    if(!strcmp(tag,"adds nothing"))return menu_text(UI_CAT_ORDER_TAG_NOTHING);
    int left=0,notes=0,alike=0,of=0,cells=0;bool painted=false;
    const std::string all=tag;
    for(size_t at=0;at<all.size();){
        size_t end=all.find_first_of(",;",at);if(end==std::string::npos)end=all.size();
        std::string part=all.substr(at,end-at);at=end+1;while(at<all.size()&&all[at]==' ')++at;
        const size_t file=part.rfind(": ");if(file!=std::string::npos)part=part.substr(file+2);
        int a=0,b=0;
        if((a=number_before(part," left out"))>=0)left+=a;
        else if((a=number_before(part," caveat"))>=0)notes+=a;
        else if(sscanf(part.c_str(),"%d/%d tables alike",&a,&b)==2){alike+=a;of+=b;}
        else if((a=number_before(part," cell"))>=0){cells+=a;painted=true;}
        else return tag;
    }
    std::string out;
    const auto add=[&out](const std::string &s){if(!out.empty())out+=", ";out+=s;};
    if(left)add(say(UI_CAT_ORDER_TAG_LEFT,left));
    if(notes)add(say(UI_CAT_ORDER_TAG_NOTES,notes));
    if(of)add(say(UI_CAT_ORDER_TAG_ALIKE,alike,of));
    if(painted)add(say(UI_CAT_ORDER_TAG_CELLS,cells));
    return out.empty()?tag:out;
}

// A merge's lines (this run's, or with ahead those made for the next start): the summaries plain, changes left out
// orange, caveats yellow, mods that add nothing or are partly alike grey. Read and put in plain words when the section
// refreshes (merge_refresh), not every frame.
struct MergeLine{std::string text;int kind;};
static std::vector<MergeLine> merge_shown[2],ids_shown;   // [0] this run's, [1] the next start's; the content mods' numbers
static void merge_refresh() {
    char line[320];int kind=0;
    for(int ahead=0;ahead<2;++ahead){
        merge_shown[ahead].clear();
        for(int i=0;ahead?bdat_merge_next_status(i,line,sizeof line,&kind):bdat_merge_status(i,line,sizeof line,&kind);++i)
            merge_shown[ahead].push_back({plain_line(line),kind});
    }
    // the numbers handed out to content mods this run (runtime/mod_ids.c): a line per mod with a mod.json, then the
    // numbers moved from the ones a mod's files use (yellow) and the names that got none (orange)
    ids_shown.clear();
    for(int i=0;mod_ids_status(i,line,sizeof line,&kind);++i)ids_shown.push_back({with_names(line),kind==2?1:kind==1?2:0});
}

// The last place on the Load order tab the cursor can stand on: whether it does, and that place's top. What is under it
// is text, which moving the cursor never brings into view (page_scroll). Called after each such widget in turn; along
// for one on the same row as the widget before it.
static bool foot_focused;static float foot_top;
static std::vector<ImGuiID> foot_ids,foot_were;   // those places this frame and the last one, in order
// A tooltip of whole sentences, in lines: as one it would run off a narrow screen.
static void tip(UiTextId text) {
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24);
    ImGui::TextUnformatted(menu_text(text));
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

static ImGuiID foot_placed;   // where foot_follow put the cursor, until it moves: no tooltip there, over what the press gave
static void foot_item(bool along=false) {
    foot_focused=(along&&foot_focused)||ImGui::IsItemFocused();
    foot_top=ImGui::GetItemRectMin().y;
    foot_ids.push_back(ImGui::GetItemID());
}

// The place under a pad's or keyboard's cursor is gone (Revert to the start-up list, once it is pressed): the cursor goes to the next one
// that is left, else to the last. Without that it is nowhere until the next press. A mouse has no cursor to move.
static void foot_follow() {
    ImGuiContext &g=*ImGui::GetCurrentContext();
    if(g.NavId!=foot_placed||!g.NavCursorVisible)foot_placed=0;
    const auto has=[](const std::vector<ImGuiID> &v,ImGuiID id){for(ImGuiID i:v)if(i==id)return true;return false;};
    if(g.NavCursorVisible&&g.NavWindow==g.CurrentWindow&&!foot_ids.empty()&&g.NavId&&!has(foot_ids,g.NavId)&&(has(foot_were,g.NavId)||!g.NavIdIsAlive)){
        if(has(foot_were,g.NavId)){
            size_t k=0;while(foot_were[k]!=g.NavId)++k;
            while(k<foot_were.size()&&!has(foot_ids,foot_were[k]))++k;
            foot_placed=k<foot_were.size()?foot_were[k]:foot_ids.back();
        }else foot_placed=foot_ids.front();   // it went while the mouse was in use: Up would find nothing above where it was
        ImGui::SetFocusID(foot_placed,g.CurrentWindow);
        ImGui::SetNavCursorVisible(true);
    }
    foot_were.swap(foot_ids);
}

// ---- moving a mod (order_carry.h): with the pad or the keyboard it is picked up, carried and put down; the mouse drags it
static OrderCarry carry;
static int carry_frame=-2;   // the last frame the rows were drawn: a mod held when the page wasn't drawn goes back
static ModsOrderState order_state;
static char order_follow[65];   // the row that takes the cursor and is scrolled to at the next drawing ("" none)
enum{ORDER_ROWS=2*ROMFS_MODS_MAX};   // the mods past the most at once are listed too, to be moved up or turned off
static struct{ImGuiID id[ORDER_ROWS];float top[ORDER_ROWS],bottom[ORDER_ROWS];int n;float view,shorter;} order_rows;   // as last drawn, by place; the page's height, and by how much less it is now

static void order_put_back(const char *why) {
    if(!carry.held())return;
    rt_log("mods: %s put back, the order stays (%s)",carry.id,why);
    snprintf(order_follow,sizeof order_follow,"%s",carry.id);
    if(carry.mouse)ImGui::ClearActiveID();   // the button still down is no new drag
    carry.let_go();
}

ModsOrderState mods_load_order_state(void) {
    ModsOrderState s=order_state;
    s.held=carry.held()&&carry_frame>=ImGui::GetFrameCount()-1;
    s.dragged=s.held&&carry.mouse;
    if(carry_frame<ImGui::GetFrameCount()-1)s=ModsOrderState{};
    return s;
}

void mods_load_order_let_go(void){order_put_back("closed");order_follow[0]=0;}

// The place the dragged mod would land at: the rows whose middle is above the mouse stay above it.
static int order_drop_place() {
    int k=0;const float y=ImGui::GetIO().MousePos.y;
    for(int p=0;p<order_rows.n;++p)if(y>(order_rows.top[p]+order_rows.bottom[p])*0.5f)k=p+1;
    return k>carry.from?k-1:k;
}

// What the pad, the keyboard and a mouse button let go of ask for, before the rows are drawn: a move of row i to place
// to, or row i turned off. Everything while a mod is held is dealt with here, so the page's own moves stay out of it.
enum{ORDER_NOTHING,ORDER_MOVE,ORDER_OFF};
static int order_input(const char (*ids)[65],int n,bool idle,int *i,int *to) {
    ImGuiContext &g=*ImGui::GetCurrentContext();
    const auto key=[](ImGuiKey pad,ImGuiKey kb){return ImGui::IsKeyPressed(pad,false)||ImGui::IsKeyPressed(kb,false);};
    const bool popup=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel);
    const bool a=key(ImGuiKey_GamepadFaceDown,ImGuiKey_Enter),b=key(ImGuiKey_GamepadFaceRight,ImGuiKey_Escape);
    const bool top=key(ImGuiKey_GamepadL2,ImGuiKey_Home),end=key(ImGuiKey_GamepadR2,ImGuiKey_End);
    if(carry.held()){
        const char *gone=carry_frame!=ImGui::GetFrameCount()-1?"the page was closed":popup?"a question came up":!idle?"the library is busy":
                         n!=carry.n||strcmp(ids[carry.from],carry.id)?"the list changed":b?"B":nullptr;
        if(!gone&&!carry.mouse&&ImGui::IsMouseClicked(0))gone="the mouse took over";
        ImGui::NavMoveRequestCancel();
        if(gone){order_put_back(gone);return ORDER_NOTHING;}
        bool down=a;
        if(carry.mouse){carry.to(order_drop_place());down=!ImGui::IsMouseDown(0);}
        else if(a){}
        else if(top)carry.to(0);
        else if(end)carry.to(n-1);
        else if(nav_vertical(false))carry.to(carry.at-1);
        else if(nav_vertical(true))carry.to(carry.at+1);
        if(!carry.mouse||down)snprintf(order_follow,sizeof order_follow,"%s",carry.id);
        if(!down)return ORDER_NOTHING;
        *i=carry.from,*to=carry.at;
        const bool moved=carry.moved();
        carry.let_go();
        return moved?ORDER_MOVE:ORDER_NOTHING;
    }
    if(!idle||popup||g.NavWindow!=g.CurrentWindow||!g.NavCursorVisible||!g.NavId)return ORDER_NOTHING;
    int on=-1;
    for(int p=0;p<n&&p<order_rows.n;++p)if(order_rows.id[p]==g.NavId)on=p;
    if(on<0)return ORDER_NOTHING;
    *i=on;
    if(key(ImGuiKey_GamepadFaceUp,ImGuiKey_Space))return ORDER_OFF;
    if(n<2)return ORDER_NOTHING;   // nowhere to move it
    if(top||end){
        ImGui::NavMoveRequestCancel();   // Home and End are the page's own keys too
        snprintf(order_follow,sizeof order_follow,"%s",ids[on]);
        *to=top?0:n-1;
        return *to!=on?ORDER_MOVE:ORDER_NOTHING;
    }
    if(a)carry.pick(ids[on],on,n,false);
    return ORDER_NOTHING;
}

// Writes the new place, once. The list is read again first: it is another one now when something else wrote it since.
static bool order_write(const char (*ids)[65],int n,int i,int to) {   // false: it could not be written
    static char now[ORDER_ROWS][65];
    bool same=romfs_mods_priority(now,ORDER_ROWS)==n;
    for(int k=0;same&&k<n;++k)same=!strcmp(now[k],ids[k]);
    if(!same){rt_log("mods: %s not moved: the list changed meanwhile",ids[i]);return true;}
    return romfs_mods_move_to(ids[i],to)!=0;   // -1, nothing to move: no failure
}

// A mod's row: a plate over the whole width, which is one place for the cursor, with its number, health and name. Its note,
// at the plate's right end, is a second place (Right from the row). The row under the mouse has buttons before the note.
// what: said in brackets after the name (NULL none). Returns whether what had no room there.
struct RowLook{const char *name,*what;bool grey,has_note;float note_w;};
enum{ROW_TOP=1,ROW_BOTTOM,ROW_OFF};   // a button pressed on it
static bool order_row(const char *id,int p,int n,const RowLook &r,float scale,bool idle,void (*row_health)(const char *id),int *press) {
    const auto px=[scale](float v){return roundf(v*scale);};
    ImGuiContext &g=*ImGui::GetCurrentContext();
    ImDrawList *dl=ImGui::GetWindowDrawList();
    const float h=roundf(ImGui::GetFrameHeight()*1.2f),fh=ImGui::GetFrameHeight();
    ImVec2 a=ImGui::GetCursorScreenPos();
    const float w=ImGui::GetContentRegionAvail().x,noted=r.has_note?r.note_w+px(6):0;
    ImGui::PushStyleColor(ImGuiCol_NavCursor,ImVec4(0,0,0,0));
    ImGui::SetNextItemAllowOverlap();
    char label[CAT_NAME+CAT_LABEL+16];snprintf(label,sizeof label,"%s###row",r.name);   // a scripted test finds it by the name
    const bool pressed=ImGui::InvisibleButton(label,ImVec2(fmaxf(w-noted,px(80)),h),ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const ImGuiID gid=ImGui::GetItemID();
    foot_item();
    order_rows.id[p]=gid,order_rows.top[p]=a.y,order_rows.bottom[p]=a.y+h;
    if(!strcmp(order_follow,id)){
        order_follow[0]=0;
        ImGui::SetFocusID(gid,g.CurrentWindow);ImGui::SetNavCursorVisible(true);
        ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
    }else if(pressed&&ImGui::IsMouseReleased(0)){   // a plain click: the cursor alone
        ImGui::SetFocusID(gid,g.CurrentWindow);ImGui::SetNavCursorVisible(true);
    }
    // the page got shorter (the restart bar and the notes above it come): the row under the cursor stays in sight
    if(order_rows.shorter>0&&g.NavId==gid&&g.NavCursorVisible&&a.y+h<=g.CurrentWindow->InnerRect.Max.y+order_rows.shorter+1)
        ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
    const bool mouse_press=g.ActiveId==gid&&g.ActiveIdSource==ImGuiInputSource_Mouse;
    if(idle&&n>1&&!carry.held()&&mouse_press&&ImGui::IsMouseDragging(0))carry.pick(id,p,n,true);
    const bool held=carry.held()&&!strcmp(carry.id,id),lifted=held&&!carry.mouse;
    const bool focus=ImGui::IsItemFocused()&&g.NavCursorVisible;
    const ImVec2 b(a.x+w,a.y+h);
    const bool under=!carry.held()&&!g.NavHighlightItemUnderNav&&ImGui::IsMouseHoveringRect(a,b)&&
                     ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if(focus){order_state.row=true;order_state.off=idle;order_state.move=idle&&n>1;order_state.has_note=r.has_note;}
    const float cut=px(8);
    if(lifted){   // over the others: moved out to the right, with a shadow under it
        a.x+=px(16);
        look::plate(dl,ImVec2(a.x+px(5),a.y+px(5)),ImVec2(b.x+px(3),b.y+px(5)),cut,IM_COL32(0,0,0,150));
        look::plate(dl,a,b,cut,look::kTabOn);look::rim(dl,a,b,cut,look::kRim,fmaxf(px(2),1.5f));
    }else look::row_plate(dl,a,b,cut,scale,focus,under);
    const float ty=roundf(a.y+(h-ImGui::GetTextLineHeight())*0.5f);
    const ImU32 col=r.grey||(held&&carry.mouse)?look::kDisabled:look::kText;
    char num[16];snprintf(num,sizeof num,"%d.",p+1);
    const float num_w=ImGui::CalcTextSize("000.").x;
    dl->AddText(ImVec2(a.x+px(8)+num_w-ImGui::CalcTextSize(num).x,ty),look::kTabText,num);
    float x=a.x+px(8)+num_w+px(4),right=b.x-noted-px(10);
    if(row_health){ImGui::SetCursorScreenPos(ImVec2(x,a.y+roundf((h-fh)*0.5f)));row_health(id);x+=fh+px(4);}
#ifdef XCX_MOD_UI_TESTING
    if(p<ORDER_ROWS){prio_row_low[p]=a;prio_row_high[p]=ImVec2(b.x-noted,b.y);prio_row_id[p]=gid;}
#endif
    if(under&&idle){   // the mouse's buttons; the cursor passes them by, it has LT / RT and X
        const char *const words[]={menu_text(UI_CAT_ORDER_TOP),menu_text(UI_CAT_ORDER_BOTTOM),menu_text(UI_MODS_TURN_OFF)};
        const float pad=ImGui::GetStyle().FramePadding.x*2,gap=px(6);
        for(int k=n>1?0:2;k<3;++k)right-=ImGui::CalcTextSize(words[k]).x+pad+gap;
        float bx=right+gap;
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav,true);
        for(int k=n>1?0:2;k<3;++k){
            ImGui::SetCursorScreenPos(ImVec2(bx,a.y+roundf((h-fh)*0.5f)));
            ImGui::BeginDisabled(k==0?p==0:k==1&&p==n-1);
            if(ImGui::Button(words[k]))*press=k+1;
            ImGui::EndDisabled();
#ifdef XCX_MOD_UI_TESTING
            prio_button_low[k]=ImGui::GetItemRectMin();prio_button_high[k]=ImGui::GetItemRectMax();prio_button_row=p;
#endif
            bx+=ImGui::CalcTextSize(words[k]).x+pad+gap;
        }
        ImGui::PopItemFlag();
    }
    const ImVec2 ts=ImGui::CalcTextSize(r.name);
    ImGui::PushStyleColor(ImGuiCol_Text,col);
    ImGui::RenderTextEllipsis(dl,ImVec2(x,ty),ImVec2(right,ty+ts.y),right,right,r.name,nullptr,&ts);
    ImGui::PopStyleColor();
    bool no_room=false;
    if(r.what){
        char what[200];snprintf(what,sizeof what,"(%s)",r.what);
        no_room=x+ts.x+px(8)+ImGui::CalcTextSize(what).x>right;
        if(!no_room)dl->AddText(ImVec2(x+ts.x+px(8),ty),IM_COL32(255,209,26,255),what);
    }
    ImGui::SetCursorScreenPos(ImVec2(b.x-r.note_w,b.y-h));
    return no_room;
}

// The dragged mod under the mouse, and the line where it lands. Near the window's top or bottom edge the page scrolls.
static void order_drag_draw(const char *name,float scale) {
    ImGuiWindow *win=ImGui::GetCurrentWindow();ImDrawList *dl=win->DrawList;
    const auto px=[scale](float v){return roundf(v*scale);};
    const float y=ImGui::GetIO().MousePos.y,x0=win->ContentRegionRect.Min.x,x1=win->WorkRect.Max.x;
    const float h=order_rows.bottom[0]-order_rows.top[0],edge=h*1.2f,gap=ImGui::GetStyle().ItemSpacing.y;
    if(carry.moved()){
        const int k=carry.at>carry.from?carry.at+1:carry.at;
        const float ly=roundf(k<order_rows.n?order_rows.top[k]-gap*0.5f:order_rows.bottom[order_rows.n-1]+gap*0.5f);
        dl->AddRectFilled(ImVec2(x0,ly-px(1.5f)),ImVec2(x1,ly+px(1.5f)),look::kRim);
    }
    const float in0=win->InnerClipRect.Min.y,in1=win->InnerClipRect.Max.y,dt=ImGui::GetIO().DeltaTime;
    // the copy stays in sight with the mouse past the page's edge, where it scrolls
    const ImVec2 a(x0+px(28),roundf(ImMax(in0+px(3),ImMin(y-h*0.5f,in1-h-px(8))))),b(x1-px(28),a.y+h);
#ifdef XCX_MOD_UI_TESTING
    prio_copy_low=a,prio_copy_high=b;
#endif
    dl=ImGui::GetForegroundDrawList();   // over the lines under the list too, which are drawn later
    dl->PushClipRect(win->InnerClipRect.Min,win->InnerClipRect.Max);
    look::plate(dl,ImVec2(a.x+px(5),a.y+px(5)),ImVec2(b.x+px(5),b.y+px(5)),px(8),IM_COL32(0,0,0,150));
    look::plate(dl,a,b,px(8),look::kTabOn);look::rim(dl,a,b,px(8),look::kRim,fmaxf(px(2),1.5f));
    dl->PushClipRect(a,b,true);
    dl->AddText(ImVec2(a.x+px(16),roundf(a.y+(h-ImGui::GetTextLineHeight())*0.5f)),look::kText,name);
    dl->PopClipRect();dl->PopClipRect();
    const float past=y<in0+edge?y-(in0+edge):y>in1-edge?y-(in1-edge):0;   // the closer to the edge, the faster
    if(past)ImGui::SetScrollY(ImGui::GetScrollY()+ImClamp(past/edge,-1.5f,1.5f)*h*14.0f*dt);
}

// Down on the last place scrolls on through the text under it before the cursor leaves the page, and Up comes back
// until that place is in view again. The right stick scrolls the page from anywhere, as on a mod's page.
static void page_scroll() {
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)||carry.held())return;   // held: the page follows the mod
    const float y=ImGui::GetScrollY();
    const float stick=ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue-ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;   // 0 in the dead zone (menu.cpp pad_events)
    if(stick)ImGui::SetScrollY(y+stick*ImGui::GetIO().DeltaTime*1400.0f);
    if(!foot_focused)return;
    const float step=ImGui::GetTextLineHeightWithSpacing()*3;
    if(nav_vertical(true)&&y<ImGui::GetScrollMaxY())ImGui::SetScrollY(y+step);
    else if(nav_vertical(false)&&foot_top<ImGui::GetWindowPos().y)ImGui::SetScrollY(y-step);
    else return;
    ImGui::NavMoveRequestCancel();
}

static void merge_line(int kind,const char *line) {
    PRIO_LINE(kind>=3?'G':kind==1?'O':kind==2?'Y':'N',line);
    if(kind>=3){ImGui::TextDisabled("%s",line);return;}   // a mod that adds nothing, or partly alike: no conflict
    if(kind)ImGui::PushStyleColor(ImGuiCol_Text,kind==1?ImVec4(1.0f,0.7f,0.4f,1):ImVec4(1.0f,0.9f,0.5f,1));
    ImGui::TextUnformatted(line);
    if(kind)ImGui::PopStyleColor();
}

// The summaries and what was left out are in sight; the finer points (notes about a mod's data, mods that match, the
// content mods' numbers), which are for the mods' authors, are one line that opens, with their count. Whether there
// was any line of the merges.
static bool merge_lines(bool ahead,bool ids) {
    const std::vector<MergeLine> &lines=merge_shown[ahead];
    int more=0;
    for(const MergeLine &l:lines){if(l.kind<2)merge_line(l.kind,l.text.c_str());else ++more;}
    if(ids)for(const MergeLine &l:ids_shown){if(l.kind==1)merge_line(1,l.text.c_str());else ++more;}
    if(!more)return !lines.empty();
    char head[200];snprintf(head,sizeof head,menu_text(UI_CAT_ORDER_MORE_HEAD),more);
    const bool open=ImGui::TreeNode(ahead?"##more_next":"##more","%s",head);
    foot_item();
    PRIO_LINE('K',head);
#ifdef XCX_MOD_UI_TESTING
    prio_more_low=ImGui::GetItemRectMin();prio_more_high=ImGui::GetItemRectMax();
#endif
    if(open){
        if(!lines.empty())ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_REPORT));
        for(const MergeLine &l:lines)if(l.kind>=2)merge_line(l.kind,l.text.c_str());
        bool first=true;
        if(ids)for(const MergeLine &l:ids_shown)if(l.kind!=1){
            if(first){ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_IDS));PRIO_LINE('I',menu_text(UI_CAT_ORDER_IDS));first=false;}
            merge_line(l.kind,l.text.c_str());
        }
        ImGui::TreePop();
    }
    return !lines.empty();
}

// What the map overlay did this run (runtime/map_overlay.c, map_overlay_line): a line per map mod (its entries, those lost to a higher
// mod), the lines about mods or entries left out (orange), and, once the enabled mods' map pieces differ from what the
// map was put together from, that they apply after a restart. Shown once the overlay was built with pieces, or when a
// map mod was turned on later. Looked at once a second (map_overlay_changed reads the pieces files' sizes and times).
static bool map_pieces() {
    static double next;static bool stale;static int state;static std::vector<MergeLine> lines;
    double now=ImGui::GetTime();
    if(now>=next){
        state=map_overlay_state();stale=map_overlay_changed()!=0;next=now+1.0;lines.clear();
        char line[400];int out=0;
        for(int i=0;map_overlay_line(i,line,sizeof line,&out);++i)lines.push_back({with_names(line),out});
    }
    if(state!=1&&!stale&&lines.empty())return false;
    ImGui::Spacing();opt_section(menu_text(UI_MODS_MAP_PIECES));
    ImGui::PushTextWrapPos(0);
    if(stale){ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.82f,0.1f,1));ImGui::TextUnformatted(menu_text(UI_MODS_MAP_STALE));ImGui::PopStyleColor();}
    for(const MergeLine &l:lines){
        if(l.kind)ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.7f,0.4f,1));   // something not used: orange, as a merge's
        ImGui::TextUnformatted(l.text.c_str());
        if(l.kind)ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    return true;
}

// The game-file mods that are on, highest priority first as romfs-enabled.txt lists them (runtime/romfs_mods.c,
// romfs_mods_priority), to be moved (which one wins) or turned off, and what the data table merges did this run
// (runtime/bdat_merge_serve.c), in plain words: a summary per file and its changes left out (orange), then the finer
// points in one line that opens (merge_lines). Shown while any is on, or when a merge ran. The list file is read again once a second and after a change.
// Once the list differs from what the game merged at start-up, it is merged ahead while the menu is open (romfs_mods_next, for the
// catalog's clashes): its lines and tags then show what the next start will have, and that start uses the files it made. A row's note opens that
// mod's own lines from the merge reports under it; Revert to the start-up list undoes the changes. Restarting is the
// restart bar's (ui/catalog_restart.h catalog_restart_bar), above F1 > Mods and the catalog.
// row_health (the catalog's Load order tab): draws a cell before each row's name (its health), NULL none. Returns
// whether the section drew anything.
static bool mod_priority(const ModLibView &v,float scale,bool idle,void (*row_health)(const char *id),bool (*turn_off)(const char *id)) {
    enum{ROWS=ORDER_ROWS};
    static char ids[ROWS][65],tag[ROWS][200],names[ROWS][CAT_NAME+CAT_LABEL+2];static int n,tag_flags[ROWS],changed[ROWS];
    static uint64_t seen=~0ull;static double next;static bool stale,listchg,write_failed;static int ahead;
    static char open_id[65];static std::vector<MergeLine> own;   // the row whose lines are open, and its lines
    const auto read_own=[](bool ahead){
        static char dl[64][320];static int dk[64];
        const int dn=bdat_merge_mod_lines(open_id,ahead,dl,dk,64);
        own.clear();for(int k=0;k<dn;++k)own.push_back({plain_line(dl[k]),dk[k]});
    };
    static uint64_t ids_seen;   // a hash of ids at the last refresh: a list that changed since clears write_failed
    double now=ImGui::GetTime();
    const auto move=[&](int i,int to){write_failed=!order_write(ids,n,i,to);next=0;};
    const auto turn=[&](int i){
        // through the library, as its On box does, so its row shows the change at once; a mod it doesn't list (a folder
        // it can't read) straight in the list file
        next=0;
        if(turn_off&&turn_off(ids[i]))return;
        bool listed=false;
        for(int k=0;k<v.count;++k)listed|=!strcmp(v.rows[k].id,ids[i])&&v.rows[k].installed;
        write_failed=listed?!modlib_set_enabled(ids[i],0):!romfs_mods_set(ids[i],0);
    };
    order_state=ModsOrderState{};
    int row=0,place=0;
    const int asked=order_input(ids,n,idle,&row,&place);
    static char off_last[65];   // the last row, asked to be turned off under the cursor
    if(asked==ORDER_MOVE)move(row,place);
    else if(asked==ORDER_OFF){snprintf(off_last,sizeof off_last,"%s",row==n-1?ids[row]:"");turn(row);}
    // a new library view at once while it is idle; during a download or install (which publishes one per chunk) once
    // a second, like the timer: each refresh looks at every mod file of the merged tables (romfs_mods_check_files)
    if((v.generation!=seen&&idle)||now>=next){
        // one look at the files for all rows; the calls below compare what it saw. It takes about 40 us a table file (0.2 s
        // for 256 mods with 20 each), so the next one waits 20 times as long as this one took: 5 % of the time at most
        const auto t0=std::chrono::steady_clock::now();
        romfs_mods_check_files();
        const double look=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
        listchg=romfs_mods_list_changed()!=0;
        n=romfs_mods_priority(ids,ROWS);stale=romfs_mods_tables_changed()!=0;seen=v.generation;next=now+(look>0.05?look*20:1.0);
        uint64_t h=1469598103934665603ull;   // fnv-1a over the ids in order
        for(int i=0;i<n;++i)for(const char *c=ids[i];;++c){h=(h^(unsigned char)*c)*1099511628211ull;if(!*c)break;}
        if(h!=ids_seen)order_put_back("the list changed");
        if(h!=ids_seen&&off_last[0]){   // gone, with no row after it: the cursor goes to the one above, not to a button below
            bool there=n<1;for(int i=0;i<n;++i)there|=!strcmp(ids[i],off_last);
            if(!there)snprintf(order_follow,sizeof order_follow,"%s",ids[n-1]);
            off_last[0]=0;
        }
        if(h!=ids_seen)write_failed=false;   // the list changed some other way (Revert, the library, another program)
        ids_seen=h;
        ahead=stale?romfs_mods_premerge_state():0;
        if(stale&&ahead!=2)next=now+(look>0.05?look*5:0.25);   // merging, or about to: look again soon
        for(int i=0;i<n;++i){
            name_of(v,ids[i],names[i],sizeof names[i]);
            changed[i]=stale?romfs_mod_changed(ids[i]):0;
            bool got=stale&&ahead==2?bdat_merge_next_mod_tag(ids[i],tag[i],sizeof tag[i],&tag_flags[i])
                                    :bdat_merge_mod_tag(ids[i],tag[i],sizeof tag[i],&tag_flags[i]);
            if(!got)tag[i][0]=0;
            else snprintf(tag[i],sizeof tag[i],"%s",plain_tag(tag[i]).c_str());
        }
        merge_refresh();
        if(open_id[0])read_own(stale&&ahead==2);
    }
    bool tags_now=!stale||ahead==2;   // tags of the list as it is: this run's, or those merged ahead for it
    const bool merges=!merge_shown[0].empty();
    if(n<1&&!merges&&!stale)return false;   // one mod on stays listed, for its Turn off
    ImGui::Spacing();opt_section(menu_text(UI_CAT_ORDER_HEAD));
    static bool on_first;bool first_now=false;   // the cursor on the first row, the page's first place
    if(n>=1){
        ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_WINS));ImGui::PopTextWrapPos();
        PRIO_LINE('B',menu_text(UI_CAT_ORDER_WINS));
        int act=0,act_row=0;
        order_rows.n=n;
        const float view=ImGui::GetCurrentWindow()->InnerRect.GetHeight();
        order_rows.shorter=order_rows.view-view;order_rows.view=view;
        for(int p=0;p<n;++p){
            const int i=carry.shown(p);   // carried with the pad, the held mod is drawn where it would land
            const char *name=names[i];
            ImGui::PushID(ids[i]);
            bool red=false;
            const char *needs=needs_of(ids[i],&red);
            const bool noted=tag[i][0]&&tags_now;   // what the merges said about it
            char label[220]="";float note_w=0;
            if(noted){
                snprintf(label,sizeof label,"(%s)##tag",tag[i]);
                note_w=fminf(ImGui::CalcTextSize(label,nullptr,true).x+ImGui::GetStyle().FramePadding.x*2,ImGui::GetContentRegionAvail().x*0.45f);
            }
            // the mods behind the restart line: updated, or turned on, since the game read its tables
            const char *what=changed[i]?menu_text(changed[i]==1?UI_MODS_CHANGED_UPDATED:UI_MODS_CHANGED_ON):nullptr;
            const ImVec2 at=ImGui::GetCursorScreenPos();
            int press=0;
            const bool below=order_row(ids[i],p,n,RowLook{name,what,needs!=nullptr,noted,note_w},scale,idle,row_health,&press);
            const float row_h=order_rows.bottom[p]-order_rows.top[p];
            if(!p)first_now=ImGui::GetCurrentContext()->NavId==order_rows.id[0];
            if(press)act=press,act_row=i;
            PRIO_LINE('P',name);
            if(needs)PRIO_LINE('L',needs);
            if(what)PRIO_LINE('V',what);
            if(noted){
                int f=tag_flags[i];
                ImVec4 c=f&BDAT_TAG_LEFT_OUT?ImVec4(1.0f,0.7f,0.4f,1):f&BDAT_TAG_CAVEAT?ImVec4(1.0f,0.9f,0.5f,1):ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                // a button that looks like the note, so a controller reaches it too: it opens this mod's lines below
                ImGui::PushStyleColor(ImGuiCol_Text,c);ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
                if(ImGui::Button(label,ImVec2(note_w,row_h))&&!carry.held()){
                    if(!strcmp(open_id,ids[i]))open_id[0]=0;
                    else{snprintf(open_id,sizeof open_id,"%s",ids[i]);read_own(stale&&ahead==2);}
                }
                foot_item(true);
                order_state.note|=ImGui::IsItemFocused()&&ImGui::GetCurrentContext()->NavCursorVisible;
                ImGui::PopStyleColor(2);PRIO_LINE('T',tag[i]);
#ifdef XCX_MOD_UI_TESTING
                if(p<32){prio_tag_low[p]=ImGui::GetItemRectMin();prio_tag_high[p]=ImGui::GetItemRectMax();prio_tag_id[p]=ImGui::GetItemID();}
#endif
                if(strcmp(open_id,ids[i])&&ImGui::IsItemHovered())tip(UI_CAT_ORDER_OWN_HINT);   // not over the open lines
            }
            ImGui::SetCursorScreenPos(at);ImGui::Dummy(ImVec2(0,row_h));
            // under the row: what it needs (listed and on, but not loaded: greyed), the restart mark without room in it, its lines
            if(needs||below){
                ImGui::Indent();ImGui::PushTextWrapPos(0);
                if(needs&&red)ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",needs);else if(needs)ImGui::TextDisabled("%s",needs);
                if(below)ImGui::TextColored(ImVec4(1.0f,0.82f,0.1f,1),"(%s)",what);
                ImGui::PopTextWrapPos();ImGui::Unindent();
            }
            if(noted&&!strcmp(open_id,ids[i])){
                ImGui::Indent();ImGui::PushTextWrapPos(0);
                if(own.empty()){ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_OWN_NONE));PRIO_LINE('E',menu_text(UI_CAT_ORDER_OWN_NONE));}
                for(const MergeLine &l:own){PRIO_LINE('D',l.text.c_str());merge_line(l.kind,l.text.c_str());}
                ImGui::PopTextWrapPos();ImGui::Unindent();
            }
            ImGui::PopID();
        }
        if(first_now&&!on_first&&!(carry.held()&&carry.mouse))ImGui::SetScrollY(0);   // arriving there, the heading above it shows too
        if(carry.held()&&carry.mouse)order_drag_draw(names[carry.from],scale);
        carry_frame=ImGui::GetFrameCount();
        if(act==ROW_OFF)turn(act_row);else if(act)move(act_row,act==ROW_TOP?0:n-1);
        // a list that could not be written says so under the list (the log says why) until the next change works
        if(write_failed){
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",menu_text(UI_MODS_LIST_WRITE_FAILED));
            ImGui::PopTextWrapPos();PRIO_LINE('F',menu_text(UI_MODS_LIST_WRITE_FAILED));
        }
    }
    on_first=first_now;
    // The merges were made at start-up and the game doesn't read its tables again, so once the list would make them
    // otherwise (romfs_mods_tables_changed) the lines say so first, instead of passing for the list as it is now, and
    // then what the list as it is now gives, once it is merged ahead.
    if(merges||stale||!ids_shown.empty()){
        ImGui::PushTextWrapPos(0);
        if(!stale){
            if(merges){ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_MERGES));PRIO_LINE('H',menu_text(UI_CAT_ORDER_MERGES));}
            merge_lines(false,true);   // with the content mods' numbers: they are of the list the game started with
            ImGui::PopTextWrapPos();
            return true;
        }
        PRIO_LINE('R',menu_text(UI_CAT_ORDER_STALE));
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.82f,0.1f,1));ImGui::TextUnformatted(menu_text(UI_CAT_ORDER_STALE));ImGui::PopStyleColor();
        // right under it Revert to the start-up list, once the list itself changed: an updated mod alone can't be undone here
        if(listchg){
            if(ImGui::Button(menu_text(UI_MODS_UNDO))){if(romfs_mods_restore_list())modlib_reread_enabled();next=0;}
            foot_item();
            PRIO_LINE('U',menu_text(UI_MODS_UNDO));
#ifdef XCX_MOD_UI_TESTING
            prio_undo_id=ImGui::GetItemID();prio_undo_low=ImGui::GetItemRectMin();prio_undo_high=ImGui::GetItemRectMax();
#endif
            if(ImGui::IsItemHovered()&&ImGui::GetItemID()!=foot_placed)tip(UI_MODS_UNDO_DESC);
        }
        // then what the next start will have. The merge begins a moment after the last change: the wait for that counts as merging
        if(ahead!=2){
            ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGING));PRIO_LINE('W',menu_text(UI_MODS_MERGING));
        }else{
            ImGui::TextDisabled("%s",menu_text(UI_CAT_ORDER_NEXT));PRIO_LINE('X',menu_text(UI_CAT_ORDER_NEXT));
            if(!merge_lines(true,false)){ImGui::TextUnformatted(menu_text(UI_CAT_ORDER_NEXT_NONE));PRIO_LINE('Z',menu_text(UI_CAT_ORDER_NEXT_NONE));}
        }
        // what the game is running with, out of the way under a heading of its own
        if(merges){
            ImGui::Spacing();
            PRIO_LINE('S',menu_text(UI_MODS_MERGES_START));
            const bool open=ImGui::TreeNode("##start","%s",menu_text(UI_MODS_MERGES_START));
            foot_item();
            if(open){
                merge_lines(false,false);
                ImGui::TreePop();
            }
        }
        ImGui::PopTextWrapPos();
    }
    return true;
}

// The catalog's Load order tab (ui/catalog_window.cpp): the Mod priority section and the map pieces' lines, which the
// Mods tab drew under its library until the catalog came. Returns whether anything was drawn.
bool mods_load_order(float scale,void (*row_health)(const char *id),bool (*turn_off)(const char *id)) {
    static ModLibView v;modlib_snapshot(&v);
    names_update(v,v.state==MODLIB_IDLE);
    foot_focused=false;foot_ids.clear();
    bool any=mod_priority(v,scale,v.state==MODLIB_IDLE,row_health,turn_off);
    any|=map_pieces();
    foot_follow();
    page_scroll();
    return any;
}

// The mods folder and the notes about it (ui/catalog_folder.h). The library itself lives in the mod catalog: its mods that are
// not installed are Available cards there, and a mod's page has Install, Update, Remove and Check the library.
static void folder_part(float scale) {
    static ModLibView v;modlib_snapshot(&v);
    catalog_folder_draw(scale,v.state==MODLIB_IDLE);
}

// XCX_NAV_TRACE=1 (a test hook, docs/testing.md "Debug traces"): the Mods tab's focus at the start and the end of each
// frame, for 8 frames after arriving at the tab and after each d-pad, A, L1/R1 or arrow key press: ImGui's nav id,
// window, layer and rectangle, the move it is making, and this page's own list focus. For focus bugs that a picture
// can't show (the cursor jumping a row, a press that moves nothing). Reached only behind TEST_HOOKS_ON().
static void nav_trace(const char *where,bool first) {
    static int on=-1;
    if(on<0)on=test_key_set("XCX_NAV_TRACE");
    if(!on)return;
    static int until=-1;int f=ImGui::GetFrameCount();
    static const ImGuiKey keys[]={ImGuiKey_GamepadDpadUp,ImGuiKey_GamepadDpadDown,ImGuiKey_GamepadDpadLeft,
        ImGuiKey_GamepadDpadRight,ImGuiKey_GamepadFaceDown,ImGuiKey_GamepadL1,ImGuiKey_GamepadR1,ImGuiKey_UpArrow,
        ImGuiKey_DownArrow,ImGuiKey_LeftArrow,ImGuiKey_RightArrow};
    char pressed[160]="";size_t n=0;
    for(ImGuiKey k:keys)if(ImGui::IsKeyPressed(k,false)&&n<sizeof pressed-24)n+=(size_t)snprintf(pressed+n,sizeof pressed-n,"%s ",ImGui::GetKeyName(k));
    if(pressed[0]||first)until=f+8;
    if(f>until)return;
    ImGuiContext &g=*GImGui;ImGuiWindow *w=g.NavWindow;
    ImRect r=w?ImGui::WindowRectRelToAbs(w,w->NavRectRel[g.NavLayer]):ImRect(),in=w?w->InnerRect:ImRect();
    rt_log("nav %s f%d keys[%s] first=%d nav=%08x win=%s layer=%d vis=%d move=%d dir=%d just=%08x init=%d rect=%.0f,%.0f-%.0f,%.0f "
           "inner=%.0f,%.0f-%.0f,%.0f",where,f,pressed,first,g.NavId,w?w->Name:"-",
           (int)g.NavLayer,g.NavCursorVisible,g.NavMoveSubmitted,(int)g.NavMoveDir,g.NavJustMovedToId,g.NavInitRequest,
           r.Min.x,r.Min.y,r.Max.x,r.Max.y,in.Min.x,in.Min.y,in.Max.x,in.Max.y);
}

void mods_page(float scale,float bottom,bool focus_first) {
    if(TEST_HOOKS_ON())nav_trace("start",focus_first);
#ifdef XCX_MOD_UI_TESTING
    prio_count=0;prio_button_row=-1;
#endif
    // Down from the menu's tabs (above this page, in the menu's own window) goes to the page's first item (the launch
    // pad), as a tab switch does: ImGui's own move would end on the menu's Continue button (ui/menu.cpp, the page's
    // NavFlattened child).
    static bool can_focus;
    {
        ImGuiContext &g=*GImGui;ImGuiWindow *nav=g.NavWindow;
        bool down=nav_vertical(true,false);
        if(down&&can_focus&&nav==ImGui::GetCurrentWindow()&&   // on the tabs, or on nothing (a page left behind took the focus away)
           (!g.NavId||ImGui::WindowRectRelToAbs(nav,nav->NavRectRel[g.NavLayer]).Max.y<=ImGui::GetCursorScreenPos().y)){
            ImGui::NavMoveRequestCancel();ImGui::SetNavCursorVisible(true);focus_first=true;
        }
    }
    // Arriving at the tab, the first row takes the focus as on the other tabs (ui/option_rows.cpp). On the tab's first
    // frame ImGui can still have the focus on the page left behind, or skip the library's box while it sizes itself
    // (a log of a switch with R1 showed the focus staying on the last tab's row, then nothing): so the request holds,
    // tried each frame, until the focus is in this page, for up to FIRST_FRAMES frames.
    enum { FIRST_FRAMES = 8 };
    static int first_frames;
    if(focus_first)first_frames=FIRST_FRAMES;
    focus_first=first_frames>0;
    if(focus_first)ImGui::NavMoveRequestCancel();   // this frame's move goes to the first row instead (option_rows.cpp)
    bool first_try=focus_first;
    if(ImGui::BeginChild("##mods_page",ImVec2(0,ImGui::GetContentRegionAvail().y-bottom),ImGuiChildFlags_NavFlattened)) {
        if(focus_first)ImGui::SetScrollY(0);   // the page's top, as the other tabs
        catalog_restart_bar(scale,true);   // "N changes apply at the next start" with Restart now
        if(catalog_launch_pad(scale,focus_first))focus_first=false;   // the banner that opens the catalog first
        if(catalog_launch_pad_ready()){   // what comes under it, once it stays where it is
        // Lua mod author mode (docs/lua-mods.md): said at the top, where nobody misses it
        if(rt_mods_author_on()){ImGui::PushTextWrapPos(0);ImGui::TextColored(ImVec4(1.0f,0.85f,0.4f,1),"%s",menu_text(UI_MODS_AUTHOR_MODE));ImGui::PopTextWrapPos();}
        folder_part(scale);   // the library itself is in the catalog
        ImGui::Spacing();
        catalog_mods_off_row(scale);
        }
    }
    ImGui::EndChild();
    can_focus=true;   // the launch pad's banner is always there to take the focus
    open_requested();   // a Lua mod's menu entry: its catalog page
    if(first_try){   // held when the focus is now in this page, else tried again next frame
        ImGuiWindow *nav=GImGui->NavWindow;
        bool held=GImGui->NavId&&nav&&strstr(nav->Name,"##mods_page");
        first_frames=held?0:first_frames-1;
    }
    if(TEST_HOOKS_ON())nav_trace("end",false);
}
