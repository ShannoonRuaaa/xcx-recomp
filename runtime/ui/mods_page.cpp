#include "mods_page.h"
#include "imgui.h"
#include <cstdint>
#include <cfloat>
#include <cstdio>
#include <cstring>
extern "C" {
#include "mods.h"
#include "mod_settings.h"
#include "mod_library.h"
#include "romfs_mods.h"
#include "mod_whole.h"
#include "bdat_merge.h"
#include "mod_ids.h"
#include "map_overlay.h"
#include "mod_status.h"
#include "ui_text.h"
// host.h is C only: the one the page needs, as declared there
int rt_restart_game(void);
int rt_restart_started(void);
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}
#include "test_hooks.h"
#include "imgui_internal.h"   // SetFocusID, NavMoveRequestCancel
#include "ui/option_rows.h"   // opt_section: the menu's section heading
#ifdef XCX_MOD_UI_TESTING
struct ModsWidget {ImGuiID id;ImGuiWindow *window;ImVec2 low,high;char mod[65],field[65];};
static ModsWidget mods_widgets[128];static int mods_widget_count;
static ImVec2 mods_row_low[MOD_UI_MAX],mods_row_high[MOD_UI_MAX];
static ImGuiID mods_button_id[MOD_BUTTON_MAX];static ImGuiWindow *mods_button_window[MOD_BUTTON_MAX];
static ImVec2 mods_button_low[MOD_BUTTON_MAX],mods_button_high[MOD_BUTTON_MAX];static int mods_button_count;
static ImVec2 mods_retry_low,mods_retry_high;static bool mods_retry_visible;
// the library list as drawn (tests/mods_library_check.cpp): its rows' labels, its entries with parts (label, parts on
// text, rect), the height of its scroll box and the most the box may take
static char lib_rows[128][100];static int lib_row_count;
static char lib_groups[16][100],lib_group_state[16][64];static ImVec2 lib_group_low[16],lib_group_high[16];static int lib_group_count;
static float lib_box_height,lib_box_max;
static ImGuiID lib_on_id;   // the picked mod's On box
static char lib_pane_mod[65];static int lib_wrapped;   // the mod the pane shows; rows whose title takes two lines
static char lib_status[16][MOD_STATUS_TEXT],lib_status_row[16][65],lib_pane_status[MOD_STATUS_TEXT],lua_page_status[MOD_STATUS_TEXT];static int lib_status_count;   // status lines drawn (mod_status.h): rows, pane, Lua page
static float lib_focus_line_bottom,lib_box_bottom;   // the focused row's line under its name; the list box's view
// the Mod priority section as drawn (tests/mods_priority_check.cpp): each line and how it looks (P a priority row,
// H the merges' heading, R the restart line, O left out, Y caveat, G grey, N a summary; M the Merge now button, W
// merging, X the next start's heading, then its lines as above, Z none to merge, S the start-up lines' heading, A the
// merge-automatically box, D a mod's own lines under its row, E none for it, U Revert to the start-up list, Q Restart
// now, L a row's unmet requirement), and the rows' Up buttons
static char prio_lines[64][340],prio_tag[64];static int prio_count;static ImVec2 prio_up_low[32],prio_up_high[32];
static ImVec2 prio_off_low[32],prio_off_high[32];static bool prio_off_shown[32];   // Turn off buttons; T lines: tags
static ImVec2 prio_merge_low,prio_merge_high,prio_auto_low,prio_auto_high,prio_undo_low,prio_undo_high,prio_restart_low,prio_restart_high;
static ImVec2 prio_tag_low[32],prio_tag_high[32];   // the rows' notes, which open their lines (D)
static ImVec2 prio_yes_low,prio_yes_high;            // the restart confirmation's Restart (C: its question)
static void prio_line(char tag,const char *text){if(prio_count<64){prio_tag[prio_count]=tag;snprintf(prio_lines[prio_count++],sizeof prio_lines[0],"%s",text);}}
#define PRIO_LINE(tag,text) prio_line(tag,text)
#else
#define PRIO_LINE(tag,text) ((void)0)
#endif
static const char *status_name(int status) {
    switch(status) {case MOD_LOADED:return "Loaded";case MOD_DISABLED:return "Disabled";case MOD_INCOMPATIBLE:return "Incompatible";case MOD_FAULTED:return "Faulted";default:return "Starting";}
}
// The name of the library entry a part belongs to: library.ini's group_name (installer/mods.py, write_info, always
// writes it with a group), else, for a library.ini written by hand without one, what the part's own name says before
// ": " (part_name: "Tweaks mod: Probe tweak"), else the entry's id.
static void group_label(const ModLibRow &r,char *out,size_t cap) {
    const char *colon=strstr(r.name,": ");
    if(r.group_name[0])snprintf(out,cap,"%s",r.group_name);
    else if(colon)snprintf(out,cap,"%.*s",(int)(colon-r.name),r.name);
    else snprintf(out,cap,"%s",r.group);
}
// A part's row under its entry: its name without the entry's name in front.
static const char *part_label(const ModLibRow &r,const char *group) {
    size_t n=strlen(group);
    if(n&&!strncmp(r.name,group,n)&&!strncmp(r.name+n,": ",2)&&r.name[n+2])return r.name+n+2;
    return r.name[0]?r.name:r.id;
}
// Between the library's list and the picked mod's pane with a controller or the arrow keys. Directional navigation only
// moves Right or Left to an item more beside than below or above, and the pane's first button sits under the mod's
// name and text, often well below its row; with a controller it also drops the focus first when the focused item's
// box reaches out of its window's visible area, which a list row's does (rows span the list box's padding). So the row
// or pane button focused at the end of a frame is remembered, and at the next frame's start (nav_switch, before
// anything is drawn) Right from a row picks it and goes to the pane's first button, Left from the pane goes back to
// the picked row, and ImGui's own move is cancelled. Up and Down inside the list are ours too: the list's rows (mod
// rows and entry rows) are recorded in the order drawn, and a move goes to the row before or after the focused one,
// which ImGui's own moves in this nested box didn't always find. From the first or last row, ImGui's move goes on
// (up to the tabs, down to Refresh).
static bool detail_focus,list_focus;
static char row_focused[65];static int row_focused_frame=-9,pane_focused_frame=-9;
static ImGuiID list_rows[256],list_rows_last[256],list_focused,want_focus;   // this frame's rows, the last frame's
static int nlist,nlist_last,list_focused_frame=-9;
static bool nav_pressed(bool right) {
    return right?ImGui::IsKeyPressed(ImGuiKey_RightArrow,false)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight,false)||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight,false)
               :ImGui::IsKeyPressed(ImGuiKey_LeftArrow,false)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft,false)||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft,false);
}
static bool nav_vertical(bool down,bool repeat=true) {   // held, it repeats as ImGui's own moves do (repeat)
    return down?ImGui::IsKeyPressed(ImGuiKey_DownArrow,repeat)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown,repeat)||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown,repeat)
              :ImGui::IsKeyPressed(ImGuiKey_UpArrow,repeat)||ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp,repeat)||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp,repeat);
}
// At the start of the library, before its rows: Right, Left, Up or Down from what was focused at the end of the last
// frame.
static void nav_switch(char *picked,size_t cap) {
    int last=ImGui::GetFrameCount()-1;
    memcpy(list_rows_last,list_rows,sizeof list_rows);nlist_last=nlist;nlist=0;
    bool down=nav_vertical(true),up=!down&&nav_vertical(false);
    if(row_focused_frame==last&&nav_pressed(true)){
        ImGui::NavMoveRequestCancel();snprintf(picked,cap,"%s",row_focused);detail_focus=true;
    }else if(pane_focused_frame==last&&nav_pressed(false)){
        ImGui::NavMoveRequestCancel();list_focus=true;
    }else if(list_focused_frame==last&&(down||up)){
        int k=0;while(k<nlist_last&&list_rows_last[k]!=list_focused)k++;
        int to=k+(down?1:-1);
        if(k<nlist_last&&to>=0&&to<nlist_last){ImGui::NavMoveRequestCancel();want_focus=list_rows_last[to];}
    }
}
static void focus_here() {   // the last item drawn, set straight away and highlighted, so A (which presses only a
    ImGui::SetFocusID(ImGui::GetItemID(),ImGui::GetCurrentWindow());   // highlighted item) works on it
    ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);ImGui::SetNavCursorVisible(true);
}
// After each of the pane's buttons: the first one drawn takes the focus Right asked for; a focused one is remembered.
static void pane_item() {
    if(detail_focus){focus_here();detail_focus=false;}
    if(ImGui::IsItemFocused())pane_focused_frame=ImGui::GetFrameCount();
}
static void focus_last() { focus_here();list_focus=false; }   // back in the list, on the picked row
// After each of the list's rows (a mod's, or an entry's): kept in the drawn order, focused when Up or Down asked for
// it, and remembered when focused. 1 when it took the focus here.
static bool list_item() {
    ImGuiID id=ImGui::GetItemID();bool took=false;
    if(nlist<256)list_rows[nlist++]=id;
    if(want_focus==id){focus_here();want_focus=0;took=true;}
    if(ImGui::IsItemFocused()){list_focused=id;list_focused_frame=ImGui::GetFrameCount();}
    return took;
}

// A row is its name and the line under it (On, Off, "2 of 6 parts on"). When the focus has just moved onto the name
// (the d-pad, the arrow keys, Left back from the pane), the list scrolls so that line shows too: ImGui's own scroll
// keeps only the name in view. Called after the line, with the name's id and top left.
static void keep_row_in_view(ImGuiID id,ImVec2 top,bool moved_here) {
#ifdef XCX_MOD_UI_TESTING
    if(GImGui->NavId==id)lib_focus_line_bottom=ImGui::GetItemRectMax().y;
#endif
    if(!moved_here&&GImGui->NavJustMovedToId!=id)return;
    ImRect row(top,ImGui::GetItemRectMax());row.Max.y+=ImGui::GetStyle().ItemSpacing.y;
    ImGui::ScrollToRect(ImGui::GetCurrentWindow(),row,ImGuiScrollFlags_KeepVisibleEdgeY);
}

// A row's title: one line, or for a long one two lines wrapped to the list's width (the rest cut), so it can be read.
static bool row_title(const char *label,bool selected) {
    float wrap=ImGui::GetContentRegionAvail().x,line=ImGui::GetTextLineHeight();
    if(ImGui::CalcTextSize(label,nullptr,false,wrap).y<line*1.5f)return ImGui::Selectable(label,selected);
#ifdef XCX_MOD_UI_TESTING
    lib_wrapped++;
#endif
    ImVec2 at=ImGui::GetCursorScreenPos();
    bool pressed=ImGui::Selectable("##title",selected,0,ImVec2(0,line*2));
    ImVec4 clip(at.x,at.y,at.x+wrap,at.y+line*2);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),ImGui::GetFontSize(),at,ImGui::GetColorU32(ImGuiCol_Text),label,
                                        nullptr,wrap,&clip);
    return pressed;
}

// An enabled game-file mod left out (romfs_mods_unmet: as the file map decided), for its requirements or for a
// number or key it gives something it adds: the line to show greyed, or NULL. Asked again when the mods change (a capability
// switched, a mod updated or turned on) and once a second.
// *red: a mod that is all or nothing, or made for other game versions (runtime/mod_whole.c): the player's switch is
// on and the mod does nothing, which a game update can bring about with no change of theirs, so it stands out.
static const char *needs_of(const char *id,bool *red) {
    static char ids[128][65],line[128][ROMFS_MOD_WHY+400];static bool reds[128];static int n;static double next;static uint32_t gen;
    double now=ImGui::GetTime();uint32_t g=romfs_mods_generation();
    if(now>=next||g!=gen||n>=128){n=0;next=now+1.0;gen=g;}   // full: read again (more mods than rows shown at once)
    for(int i=0;i<n;++i)if(!strcmp(ids[i],id)){*red=reds[i];return line[i][0]?line[i]:nullptr;}
    char why[ROMFS_MOD_WHY];int unmet=romfs_mods_unmet(id,why,sizeof why);
    snprintf(ids[n],sizeof ids[n],"%s",id);
    reds[n]=unmet==ROMFS_MOD_UNFIT||unmet==ROMFS_MOD_VERSION;*red=reds[n];
    if(unmet==2)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_NEEDS_BAD));
    else if(unmet==ROMFS_MOD_UNFIT)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NOT_APPLIED),why);
    else if(unmet==ROMFS_MOD_VERSION&&why[0])snprintf(line[n],sizeof line[n],menu_text(UI_MODS_WRONG_VERSION),why,mod_whole_game_version());
    else if(unmet==ROMFS_MOD_VERSION)snprintf(line[n],sizeof line[n],"%s",menu_text(UI_MODS_VERSIONS_BAD));
    else if(unmet==ROMFS_MOD_NUMBERED)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NUMBERED),why);
    else if(unmet)snprintf(line[n],sizeof line[n],menu_text(UI_MODS_NEEDS),why);
    else line[n][0]=0;
    return line[n++][0]?line[n-1]:nullptr;
}

static void library_row(const ModLibRow &r,int i,int &index,char *picked,size_t cap,bool focus,const char *label) {
    ImGui::PushID(r.id);
    if(row_title(label,i==index)){snprintf(picked,cap,"%s",r.id);index=i;}
    ImGuiID id=ImGui::GetItemID();ImVec2 top=ImGui::GetItemRectMin();
    bool back=(list_focus&&i==index)||focus;
    if(back)focus_last();   // back from the pane, or the tab's first focus (as the other tabs' first row)
    back|=list_item();
    if(ImGui::IsItemFocused()){   // the row the cursor is on is the picked one: the pane shows it without pressing A
        snprintf(row_focused,sizeof row_focused,"%s",r.id);row_focused_frame=ImGui::GetFrameCount();
        if(index!=i){snprintf(picked,cap,"%s",r.id);index=i;}
    }
#ifdef XCX_MOD_UI_TESTING
    if(lib_row_count<128)snprintf(lib_rows[lib_row_count++],sizeof lib_rows[0],"%s",label);
#endif
    UiTextId state=!r.installed?UI_MODS_STATE_AVAILABLE:r.update&&r.in_library?UI_MODS_STATE_UPDATE:r.enabled?UI_MODS_STATE_ON:UI_MODS_STATE_OFF;
    bool red=false;
    const char *needs=r.installed&&r.enabled&&!strcmp(r.kind,"romfs")?needs_of(r.id,&red):nullptr;
    if(needs){   // on, but left out: the reason, and an update pending under it (it may drop the requirement)
        ImGui::PushTextWrapPos(0);   // the column is narrow
        if(red)ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",needs);else ImGui::TextDisabled("%s",needs);
        ImGui::PopTextWrapPos();
        if(state==UI_MODS_STATE_UPDATE)ImGui::TextDisabled("%s",menu_text(state));
    }else{
        ImGui::TextDisabled("%s",menu_text(state));
    }
    char status[MOD_STATUS_TEXT];   // a feature's line about the save held (mod_status.h), while the mod is on
    if(r.installed&&r.enabled&&mod_status_line(r.id,status,sizeof status)){
        ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",status);ImGui::PopTextWrapPos();
#ifdef XCX_MOD_UI_TESTING
        if(lib_status_count<16){snprintf(lib_status[lib_status_count],sizeof lib_status[0],"%s",status);snprintf(lib_status_row[lib_status_count++],sizeof lib_status_row[0],"%s",r.id);}
#endif
    }
    keep_row_in_view(id,top,back);ImGui::Spacing();ImGui::PopID();
}

static char requested_owner[65],requested_page[65];
void mods_page_select(const char *owner,const char *page){snprintf(requested_owner,sizeof requested_owner,"%s",owner);snprintf(requested_page,sizeof requested_page,"%s",page);}

// A merge's lines (this run's, or with ahead those made for the next start): the summaries plain, changes left out
// orange, caveats yellow, mods that add nothing or are partly alike grey. The count drawn.
static void merge_line(int kind,const char *line) {
    if(kind>=3){ImGui::TextDisabled("%s",line);return;}   // a mod that adds nothing, or partly alike: no conflict
    if(kind)ImGui::PushStyleColor(ImGuiCol_Text,kind==1?ImVec4(1.0f,0.7f,0.4f,1):ImVec4(1.0f,0.9f,0.5f,1));
    ImGui::TextUnformatted(line);
    if(kind)ImGui::PopStyleColor();
}

static int merge_lines(bool ahead) {
    char line[320];int kind=0,i=0;
    for(;ahead?bdat_merge_next_status(i,line,sizeof line,&kind):bdat_merge_status(i,line,sizeof line,&kind);++i){
        PRIO_LINE(kind>=3?'G':kind==1?'O':kind==2?'Y':'N',line);
        merge_line(kind,line);
    }
    return i;
}

// The numbers handed out to content mods this run (runtime/mod_ids.c): a line per mod with a mod.json, then the
// numbers moved from the ones a mod's files use (yellow) and the names that got none (orange).
static void id_lines() {
    char line[320];int kind=0;
    for(int i=0;mod_ids_status(i,line,sizeof line,&kind);++i){
        if(!i){ImGui::Spacing();ImGui::TextDisabled("%s",menu_text(UI_MODS_IDS));PRIO_LINE('I',menu_text(UI_MODS_IDS));}
        PRIO_LINE(kind==2?'O':kind==1?'Y':'N',line);merge_line(kind==2?1:kind==1?2:0,line);
    }
}

// What the map overlay did this run (runtime/map_overlay.c, map_overlay_line): a line per map mod (its entries, those lost to a higher
// mod), the lines about mods or entries left out (orange), and, once the enabled mods' map pieces differ from what the
// map was put together from, that they apply after a restart. Shown once the overlay was built with pieces, or when a
// map mod was turned on later. Looked at once a second (map_overlay_changed reads the pieces files' sizes and times).
static void map_pieces() {
    static double next;static bool stale;static int state;
    double now=ImGui::GetTime();
    if(now>=next){state=map_overlay_state();stale=map_overlay_changed()!=0;next=now+1.0;}
    char line[400];
    int out=0;
    if(state!=1&&!stale&&!map_overlay_line(0,line,sizeof line,&out))return;
    ImGui::Spacing();opt_section(menu_text(UI_MODS_MAP_PIECES));
    ImGui::PushTextWrapPos(0);
    if(stale){ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.82f,0.1f,1));ImGui::TextUnformatted(menu_text(UI_MODS_MAP_STALE));ImGui::PopStyleColor();}
    for(int i=0;map_overlay_line(i,line,sizeof line,&out);++i){
        if(out)ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.7f,0.4f,1));   // something not used: orange, as a merge's
        ImGui::TextUnformatted(line);
        if(out)ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
}

// The game-file mods that are on, highest priority first as romfs-enabled.txt lists them (runtime/romfs_mods.c,
// romfs_mods_priority), with Up and Down to change which one wins, and what the data table merges did this run
// (runtime/bdat_merge_serve.c): a summary per file, then its changes left out (orange) and caveats (yellow). Shown
// while any is on, or when a merge ran. The list file is read again once a second and after a change.
// Once the list differs from what the game merged at start-up, Merge now merges it ahead (romfs_mods_premerge): its
// lines and tags then show what the next start will have, and that start uses the files it made. "Merge
// automatically" (bdat_merge_auto) has romfs_mods.c do that by itself after each change. A row's note opens that
// mod's own lines from the merge reports under it; Revert to the start-up list undoes the changes, and Restart now
// restarts the game (asking first in the world: anything since the last save would be lost).
static void mod_priority(const ModLibView &v,bool idle) {
    static char ids[32][65],tag[32][200];static int n,tag_flags[32],changed[32];
    static uint64_t seen=~0ull;static double next;static bool stale,listchg,restart_failed,write_failed;static int ahead;
    static char open_id[65],dl[64][320];static int dk[64],dn;   // the row whose lines are open, and its lines
    static uint64_t ids_seen;   // a hash of ids at the last refresh: a list that changed since clears write_failed
    double now=ImGui::GetTime();
    // a new library view at once while it is idle; during a download or install (which publishes one per chunk) once
    // a second, like the timer: each refresh looks at every mod file of the merged tables (romfs_mods_check_files)
    if((v.generation!=seen&&idle)||now>=next){
        romfs_mods_check_files();   // one look at the files for all rows; the calls below compare what it saw
        listchg=romfs_mods_list_changed()!=0;
        n=romfs_mods_priority(ids,32);stale=romfs_mods_tables_changed()!=0;seen=v.generation;next=now+1.0;
        uint64_t h=1469598103934665603ull;   // fnv-1a over the ids in order
        for(int i=0;i<n;++i)for(const char *c=ids[i];;++c){h=(h^(unsigned char)*c)*1099511628211ull;if(!*c)break;}
        if(h!=ids_seen)write_failed=false;   // the list changed some other way (Revert, the library, another program)
        ids_seen=h;
        ahead=stale?romfs_mods_premerge_state():0;
        if(ahead==1||(stale&&!ahead&&romfs_mods_auto_merge()))next=now+0.25;   // merging, or about to: look again soon
        for(int i=0;i<n;++i){
            changed[i]=stale?romfs_mod_changed(ids[i]):0;
            bool got=stale&&ahead==2?bdat_merge_next_mod_tag(ids[i],tag[i],sizeof tag[i],&tag_flags[i])
                                    :bdat_merge_mod_tag(ids[i],tag[i],sizeof tag[i],&tag_flags[i]);
            if(!got)tag[i][0]=0;
        }
        if(open_id[0])dn=bdat_merge_mod_lines(open_id,stale&&ahead==2,dl,dk,64);
    }
    bool tags_now=!stale||ahead==2;   // tags of the list as it is: this run's, or those merged ahead for it
    char line[320];int kind=0;bool merges=bdat_merge_status(0,line,sizeof line,&kind)!=0;
    if(n<1&&!merges&&!stale)return;   // one mod on stays listed, for its Turn off
    ImGui::Spacing();opt_section(menu_text(UI_MODS_PRIORITY));
    bool autom=romfs_mods_auto_merge()!=0;
    if(ImGui::Checkbox(menu_text(UI_MODS_MERGE_AUTO),&autom)){romfs_mods_set_auto_merge(autom);next=0;}
    PRIO_LINE('A',menu_text(UI_MODS_MERGE_AUTO));
#ifdef XCX_MOD_UI_TESTING
    prio_auto_low=ImGui::GetItemRectMin();prio_auto_high=ImGui::GetItemRectMax();
#endif
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",menu_text(UI_MODS_MERGE_AUTO_DESC));
    if(n>=1){
        ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",menu_text(UI_MODS_PRIORITY_NOTE));ImGui::PopTextWrapPos();
        int move=-1,off=-1;bool up=false;
        for(int i=0;i<n;++i){
            const char *name=ids[i];
            for(int k=0;k<v.count;++k)if(!strcmp(v.rows[k].id,ids[i])&&v.rows[k].name[0])name=v.rows[k].name;
            ImGui::PushID(ids[i]);
            ImGui::BeginDisabled(!idle||i==0);if(ImGui::Button(menu_text(UI_MODS_UP))){move=i;up=true;}ImGui::EndDisabled();
#ifdef XCX_MOD_UI_TESTING
            if(i<32){prio_up_low[i]=ImGui::GetItemRectMin();prio_up_high[i]=ImGui::GetItemRectMax();}
#endif
            ImGui::SameLine();
            ImGui::BeginDisabled(!idle||i==n-1);if(ImGui::Button(menu_text(UI_MODS_DOWN))){move=i;up=false;}ImGui::EndDisabled();
            ImGui::SameLine();   // every mod can be turned off from here, beside its Up and Down
            ImGui::BeginDisabled(!idle);if(ImGui::Button(menu_text(UI_MODS_TURN_OFF)))off=i;ImGui::EndDisabled();
#ifdef XCX_MOD_UI_TESTING
            if(i<32){prio_off_low[i]=ImGui::GetItemRectMin();prio_off_high[i]=ImGui::GetItemRectMax();prio_off_shown[i]=true;}
#endif
            bool red=false;
            const char *needs=needs_of(ids[i],&red);
            ImGui::SameLine();
            if(needs){   // listed and on, but not loaded: greyed, with what it needs
                ImGui::TextDisabled("%d. %s",i+1,name);PRIO_LINE('P',name);
                ImGui::SameLine();ImGui::PushTextWrapPos(0);   // a file and its fix: longer than the row
                if(red)ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",needs);else ImGui::TextDisabled("%s",needs);
                ImGui::PopTextWrapPos();PRIO_LINE('L',needs);
            }else{ImGui::Text("%d. %s",i+1,name);PRIO_LINE('P',name);}
            // the mods behind the restart line: updated, or turned on, since the game read its tables
            if(changed[i]){
                const char *what=menu_text(changed[i]==1?UI_MODS_CHANGED_UPDATED:UI_MODS_CHANGED_ON);
                ImGui::SameLine();ImGui::TextColored(ImVec4(1.0f,0.82f,0.1f,1),"(%s)",what);PRIO_LINE('V',what);
            }
            // what the merges said about it, after its name
            if(tag[i][0]&&tags_now){
                ImGui::SameLine();
                int f=tag_flags[i];
                ImVec4 c=f&BDAT_TAG_LEFT_OUT?ImVec4(1.0f,0.7f,0.4f,1):f&BDAT_TAG_CAVEAT?ImVec4(1.0f,0.9f,0.5f,1):ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                // a button that looks like the note, so a controller reaches it too: it opens this mod's lines below
                char label[220];snprintf(label,sizeof label,"(%s)##tag",tag[i]);
                ImGui::PushStyleColor(ImGuiCol_Text,c);ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
                if(ImGui::SmallButton(label)){
                    if(!strcmp(open_id,ids[i]))open_id[0]=0;
                    else{snprintf(open_id,sizeof open_id,"%s",ids[i]);dn=bdat_merge_mod_lines(open_id,stale&&ahead==2,dl,dk,64);}
                }
                ImGui::PopStyleColor(2);PRIO_LINE('T',tag[i]);
#ifdef XCX_MOD_UI_TESTING
                if(i<32){prio_tag_low[i]=ImGui::GetItemRectMin();prio_tag_high[i]=ImGui::GetItemRectMax();}
#endif
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",menu_text(UI_MODS_DETAILS_HINT));
                if(!strcmp(open_id,ids[i])){
                    ImGui::Indent();ImGui::PushTextWrapPos(0);
                    if(!dn){ImGui::TextDisabled("%s",menu_text(UI_MODS_DETAILS_NONE));PRIO_LINE('E',menu_text(UI_MODS_DETAILS_NONE));}
                    for(int k=0;k<dn;++k){merge_line(dk[k],dl[k]);PRIO_LINE('D',dl[k]);}
                    ImGui::PopTextWrapPos();ImGui::Unindent();
                }
            }
            ImGui::PopID();
        }
        // a list that could not be written says so under the list (the log says why) until the next change works
        if(write_failed){
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",menu_text(UI_MODS_LIST_WRITE_FAILED));
            ImGui::PopTextWrapPos();PRIO_LINE('F',menu_text(UI_MODS_LIST_WRITE_FAILED));
        }
        if(move>=0){write_failed=romfs_mods_move(ids[move],up)==0;next=0;}   // -1, nothing to move: no failure
        // through the library, as its On box does, so its row above shows the change at once (the library says so
        // itself when it can't write the list); a mod it doesn't list (a folder it can't read) straight in the list file
        if(off>=0){
            bool listed=false;
            for(int k=0;k<v.count;++k)listed|=!strcmp(v.rows[k].id,ids[off])&&v.rows[k].installed;
            if(listed){modlib_set_enabled(ids[off],0);write_failed=false;}else write_failed=!romfs_mods_set(ids[off],0);
            next=0;
        }
    }
    // The merges were made at start-up and the game doesn't read its tables again, so once the list would make them
    // otherwise (romfs_mods_tables_changed) the lines say so first, instead of passing for the list as it is now, and
    // offer to merge the list as it is now ahead of the restart.
    if(!stale){ImGui::PushTextWrapPos(0);id_lines();ImGui::PopTextWrapPos();}   // the list the game started with only
    if(merges||stale){
        ImGui::PushTextWrapPos(0);
        if(!stale){
            ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGES));PRIO_LINE('H',menu_text(UI_MODS_MERGES));
            merge_lines(false);
            ImGui::PopTextWrapPos();
            return;
        }
        PRIO_LINE('R',menu_text(UI_MODS_MERGES_STALE));
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.82f,0.1f,1));ImGui::TextUnformatted(menu_text(UI_MODS_MERGES_STALE));ImGui::PopStyleColor();
        // the buttons right under it, in a row: Merge now (unless merging by itself), Revert to the start-up list (once
        // the list itself changed: an updated mod alone can't be undone here), Restart now
        bool can_merge=ahead==0&&!autom;
        if(can_merge){
            if(ImGui::Button(menu_text(UI_MODS_MERGE_NOW))){if(romfs_mods_premerge()){ahead=1;next=now+0.25;}}
            PRIO_LINE('M',menu_text(UI_MODS_MERGE_NOW));
#ifdef XCX_MOD_UI_TESTING
            prio_merge_low=ImGui::GetItemRectMin();prio_merge_high=ImGui::GetItemRectMax();
#endif
            ImGui::SameLine();
        }
        if(listchg){
            if(ImGui::Button(menu_text(UI_MODS_UNDO))){if(romfs_mods_restore_list())modlib_reread_enabled();next=0;}
            PRIO_LINE('U',menu_text(UI_MODS_UNDO));
#ifdef XCX_MOD_UI_TESTING
            prio_undo_low=ImGui::GetItemRectMin();prio_undo_high=ImGui::GetItemRectMax();
#endif
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",menu_text(UI_MODS_UNDO_DESC));
            ImGui::SameLine();
        }
        ImGui::BeginDisabled(ahead==1||rt_restart_started());
        if(ImGui::Button(menu_text(UI_MODS_RESTART))){
            restart_failed=false;
            if(romfs_game_in_world())ImGui::OpenPopup("##restart");   // in the world: ask first
            else if(!rt_restart_game())restart_failed=true;
        }
        ImGui::EndDisabled();
        PRIO_LINE('Q',menu_text(UI_MODS_RESTART));
#ifdef XCX_MOD_UI_TESTING
        prio_restart_low=ImGui::GetItemRectMin();prio_restart_high=ImGui::GetItemRectMax();
#endif
        if(ImGui::BeginPopupModal("##restart",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoTitleBar)){
            ImGui::TextUnformatted(menu_text(UI_MODS_RESTART_CONFIRM));PRIO_LINE('C',menu_text(UI_MODS_RESTART_CONFIRM));
            ImGui::BeginDisabled(rt_restart_started());
            if(ImGui::Button(menu_text(UI_MODS_RESTART_YES))){ImGui::CloseCurrentPopup();if(!rt_restart_game())restart_failed=true;}
            ImGui::EndDisabled();
#ifdef XCX_MOD_UI_TESTING
            prio_yes_low=ImGui::GetItemRectMin();prio_yes_high=ImGui::GetItemRectMax();
#endif
            ImGui::SameLine();
            if(ImGui::Button(menu_text(UI_MODS_RESTART_NO))||ImGui::IsKeyPressed(ImGuiKey_Escape,false)||
               ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(can_merge)ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGE_NOW_DESC));
        if(restart_failed)ImGui::TextColored(ImVec4(1.0f,0.55f,0.5f,1),"%s",menu_text(UI_MODS_RESTART_FAILED));
        // then what the next start will have; with merge automatically on there's no button: romfs_mods.c merges a moment after the last change, so the
        // wait for that already counts as merging
        if(ahead==1||(ahead==0&&autom)){
            ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGING));PRIO_LINE('W',menu_text(UI_MODS_MERGING));
        }else if(ahead==2){
            ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGES_NEXT));PRIO_LINE('X',menu_text(UI_MODS_MERGES_NEXT));
            if(!merge_lines(true)){ImGui::TextUnformatted(menu_text(UI_MODS_MERGES_NEXT_NONE));PRIO_LINE('Z',menu_text(UI_MODS_MERGES_NEXT_NONE));}
        }
        // what the game is running with, out of the way under a heading of its own
        if(merges){
            ImGui::Spacing();
            PRIO_LINE('S',menu_text(UI_MODS_MERGES_START));
            if(ImGui::TreeNode("##start","%s",menu_text(UI_MODS_MERGES_START))){
                ImGui::TextDisabled("%s",menu_text(UI_MODS_MERGES));PRIO_LINE('H',menu_text(UI_MODS_MERGES));
                merge_lines(false);
                ImGui::TreePop();
            }
        }
        ImGui::PopTextWrapPos();
    }
}

// The mod library (runtime/mod_library.c): its mods and the installed ones on the left, the picked one's text and
// buttons on the right. Jobs run on the library's thread; this only reads its view and asks. Returns whether a row
// took the first focus.
static bool lib_focusable;   // the library drew something the tab's first focus can take: a row, or Refresh enabled
static bool library_focusable() { return lib_focusable; }
static bool library(float scale,bool focus_first) {
    static ModLibView v;modlib_snapshot(&v);
    lib_focusable=v.count>0||v.state==MODLIB_IDLE;
    static char picked[65],confirm_remove[65];
    opt_section(menu_text(UI_MODS_LIBRARY));
    bool idle=v.state==MODLIB_IDLE;
    if(v.state==MODLIB_LOADING)ImGui::TextDisabled("%s",menu_text(UI_MODS_LOADING));
    else if(v.state==MODLIB_WORKING&&v.total)ImGui::TextDisabled(menu_text(UI_MODS_DOWNLOADING),v.job,v.done/1048576.0,v.total/1048576.0);
    else if(v.state==MODLIB_WORKING)ImGui::TextDisabled(menu_text(UI_MODS_WORKING),v.job);
    if(v.message[0]){
        if(v.message_error)ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.55f,0.5f,1));
        ImGui::TextWrapped("%s",v.message);
        if(v.message_error)ImGui::PopStyleColor();
    }
    for(int i=0;i<v.nnotes;++i){   // folders put in mods/ by hand: moved to the layout the game reads, or skipped and why
        if(v.notes[i].error)ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.0f,0.55f,0.5f,1));
        ImGui::TextWrapped("%s",v.notes[i].text);
        if(v.notes[i].error)ImGui::PopStyleColor();
    }
    if(!v.count){   // nothing listed (offline, or still loading): Refresh takes the tab's first focus while it can
        ImGui::TextWrapped("%s",menu_text(UI_MODS_EMPTY));
        ImGui::BeginDisabled(!idle);if(ImGui::Button(menu_text(UI_MODS_REFRESH)))modlib_refresh();ImGui::EndDisabled();
        if(focus_first&&idle){focus_here();return true;}
        return false;
    }
    nav_switch(picked,sizeof picked);   // Right / Left between the list and the pane, before anything is drawn
    int index=0;for(int i=0;i<v.count;++i)if(!strcmp(picked,v.rows[i].id))index=i;
    snprintf(picked,sizeof picked,"%s",v.rows[index].id);
    bool focused=false;
    if(ImGui::BeginTable("##library",2,ImGuiTableFlags_SizingStretchProp)){
        ImGui::TableSetupColumn("##library_list",ImGuiTableColumnFlags_WidthFixed,360*scale);
        ImGui::TableSetupColumn("##library_detail",ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        // The rows scroll in a box of their own, at most about two thirds of the page high, so the picked mod's text, its On box
        // and its buttons in the next column stay in view beside a long list.
        float rows_max=ImGui::GetWindowHeight()*0.7f;if(rows_max<160*scale)rows_max=160*scale;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(FLT_MAX,rows_max));
        ImGui::BeginChild("##library_rows",ImVec2(0,0),ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_NavFlattened);
#ifdef XCX_MOD_UI_TESTING
        lib_box_bottom=ImGui::GetCurrentWindow()->InnerRect.Max.y;lib_focus_line_bottom=0;
#endif
        // An entry's parts (library.ini group) are one row that opens on them, shut at first, so an entry with many
        // optional pieces takes one row; it opens by itself when the picked mod is one of them.
        for(int i=0;i<v.count;++i){
            const ModLibRow &r=v.rows[i];
            if(!r.group[0]){
                bool focus=focus_first&&i==index;focused|=focus;
                library_row(r,i,index,picked,sizeof picked,focus,r.name[0]?r.name:r.id);continue;
            }
            bool first=true;for(int k=0;k<i&&first;++k)if(!strcmp(v.rows[k].group,r.group))first=false;
            if(!first)continue;   // drawn under its entry's row
            char group[96];group_label(r,group,sizeof group);
            int parts=0,on=0;bool holds_pick=false;
            for(int k=i;k<v.count;++k)if(!strcmp(v.rows[k].group,r.group)){parts++;on+=v.rows[k].enabled!=0;holds_pick|=k==index;}
            ImGui::PushID("group");ImGui::PushID(r.group);
            if(holds_pick)ImGui::SetNextItemOpen(true,ImGuiCond_Appearing);
            bool focus=focus_first&&holds_pick;focused|=focus;
            bool open=ImGui::TreeNodeEx("##parts",ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_NoTreePushOnOpen,"%s",group);
            ImGuiID node=ImGui::GetItemID();ImVec2 node_top=ImGui::GetItemRectMin();
            bool node_back=(list_focus&&holds_pick&&!open)||focus;
            if(node_back)focus_last();   // the picked part is shut away (or the tab's first focus): its entry's row
            node_back|=list_item();
#ifdef XCX_MOD_UI_TESTING
            if(lib_group_count<16){
                int g=lib_group_count++;snprintf(lib_groups[g],sizeof lib_groups[0],"%s",group);
                snprintf(lib_group_state[g],sizeof lib_group_state[0],menu_text(UI_MODS_STATE_PARTS),on,parts);
                lib_group_low[g]=ImGui::GetItemRectMin();lib_group_high[g]=ImGui::GetItemRectMax();
            }
#endif
            ImGui::TextDisabled(menu_text(UI_MODS_STATE_PARTS),on,parts);
            keep_row_in_view(node,node_top,node_back);ImGui::Spacing();
            ImGui::PopID();ImGui::PopID();
            if(open){
                ImGui::Indent();
                for(int k=i;k<v.count;++k)if(!strcmp(v.rows[k].group,r.group))
                    library_row(v.rows[k],k,index,picked,sizeof picked,false,part_label(v.rows[k],group));
                ImGui::Unindent();
            }
        }
        ImGui::EndChild();
        list_focus=false;want_focus=0;   // asked for and not drawn (the list changed): dropped
        if(v.hidden)ImGui::TextDisabled(menu_text(UI_MODS_HIDDEN),v.hidden,MODLIB_ROWS);
#ifdef XCX_MOD_UI_TESTING
        lib_box_height=ImGui::GetItemRectSize().y;lib_box_max=rows_max;
#endif
        ImGui::BeginDisabled(!idle);if(ImGui::Button(menu_text(UI_MODS_REFRESH)))modlib_refresh();ImGui::EndDisabled();
        ImGui::TableNextColumn();
        const ModLibRow &r=v.rows[index];ImGui::PushID(r.id);
#ifdef XCX_MOD_UI_TESTING
        snprintf(lib_pane_mod,sizeof lib_pane_mod,"%s",r.id);
#endif
        ImGui::TextUnformatted(r.name[0]?r.name:r.id);
        {   // the row's status line again, at the top of its pane, under its name (mod_status.h)
            char status[MOD_STATUS_TEXT];
            if(r.installed&&r.enabled&&mod_status_line(r.id,status,sizeof status)){
                ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",status);ImGui::PopTextWrapPos();
#ifdef XCX_MOD_UI_TESTING
                snprintf(lib_pane_status,sizeof lib_pane_status,"%s",status);
#endif
            }
        }
        if(r.author[0])ImGui::TextDisabled(menu_text(UI_MODS_BY),r.author);
        {   // the mod's description in the menu language when its library.ini has one (built-in mods carry all three)
            const char *lang=menu_lang(),*d=r.description;
            if(!strcmp(lang,"ru")&&r.description_ru[0])d=r.description_ru;
            else if(!strcmp(lang,"zh-Hans")&&r.description_zh_hans[0])d=r.description_zh_hans;
            if(d[0])ImGui::TextWrapped("%s",d);
        }
        if(r.notes[0]){ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",r.notes);ImGui::PopTextWrapPos();}
        ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",menu_text(strcmp(r.kind,"lua")?UI_MODS_KIND_ROMFS:UI_MODS_KIND_LUA));ImGui::PopTextWrapPos();
        if(r.installed&&r.enabled&&!strcmp(r.kind,"romfs")){   // its place in the Mod priority list below
            static char rank_id[65];static int rank,ranks;static double rank_next;static uint64_t rank_gen=~0ull;
            if(strcmp(rank_id,r.id)||(v.generation!=rank_gen&&idle)||ImGui::GetTime()>=rank_next){   // as mod_priority
                rank_gen=v.generation;
                char ids[32][65];ranks=romfs_mods_priority(ids,32);rank=0;
                for(int k=0;k<ranks;++k)if(!strcmp(ids[k],r.id))rank=k+1;
                snprintf(rank_id,sizeof rank_id,"%s",r.id);rank_next=ImGui::GetTime()+1.0;
            }
            if(rank){
                ImGui::TextDisabled(menu_text(UI_MODS_PRIORITY_OF),rank,ranks);
#ifdef XCX_MOD_UI_TESTING
                char t[96];snprintf(t,sizeof t,menu_text(UI_MODS_PRIORITY_OF),rank,ranks);PRIO_LINE('K',t);
#endif
            }
        }
        if(r.in_library&&!strcmp(r.kind,"romfs")&&(!r.installed||r.update)&&r.homepage[0]){
            ImGui::PushTextWrapPos(0);ImGui::TextDisabled(menu_text(UI_MODS_SOURCE),r.size/1048576.0,r.homepage);ImGui::PopTextWrapPos();
        }
        ImGui::Spacing();
        ImGui::BeginDisabled(!idle);
        if(r.in_library&&(!r.installed||r.update)){
            if(ImGui::Button(menu_text(r.installed?UI_MODS_UPDATE:UI_MODS_INSTALL))){modlib_install(r.id);confirm_remove[0]=0;}
            pane_item();
            ImGui::SameLine();
        }
        if(r.installed){
            bool on=r.enabled!=0;
            if(ImGui::Checkbox(menu_text(UI_MODS_ON),&on))modlib_set_enabled(r.id,on);
#ifdef XCX_MOD_UI_TESTING
            lib_on_id=ImGui::GetItemID();
#endif
            pane_item();
            ImGui::SameLine(0,24*scale);
            bool sure=!strcmp(confirm_remove,r.id);
            ImGui::BeginDisabled(r.builtin!=0);   // shipped with the build: turned off, never removed
            if(ImGui::Button(menu_text(sure?UI_MODS_REMOVE_CONFIRM:UI_MODS_REMOVE))){
                if(sure){modlib_remove(r.id);confirm_remove[0]=0;}else snprintf(confirm_remove,sizeof confirm_remove,"%s",r.id);
            }
            ImGui::EndDisabled();
            pane_item();
            if(r.builtin){ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",menu_text(UI_MODS_BUILTIN));ImGui::PopTextWrapPos();}
        }
        ImGui::EndDisabled();
        detail_focus=false;   // nothing to focus (busy, or no button): dropped
        if(strcmp(confirm_remove,r.id))confirm_remove[0]=0;   // another mod picked: the second press starts over
        ImGui::PopID();ImGui::EndTable();
    }
    mod_priority(v,idle);
    map_pieces();
    return focused;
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
           "inner=%.0f,%.0f-%.0f,%.0f listf=%08x@%d want=%08x",where,f,pressed,first,g.NavId,w?w->Name:"-",
           (int)g.NavLayer,g.NavCursorVisible,g.NavMoveSubmitted,(int)g.NavMoveDir,g.NavJustMovedToId,g.NavInitRequest,
           r.Min.x,r.Min.y,r.Max.x,r.Max.y,in.Min.x,in.Min.y,in.Max.x,in.Max.y,list_focused,list_focused_frame,want_focus);
}

void mods_page(float scale,float bottom,bool focus_first) {
    if(TEST_HOOKS_ON())nav_trace("start",focus_first);
#ifdef XCX_MOD_UI_TESTING
    mods_widget_count=0;mods_retry_visible=false;mods_button_count=0;prio_count=0;memset(prio_off_shown,0,sizeof prio_off_shown);lib_row_count=0;lib_group_count=0;lib_wrapped=0;lib_status_count=0;lib_pane_status[0]=0;lua_page_status[0]=0;
#endif
    mod_ui_interaction(1);
    static ModSnapshot snapshot;mod_ui_snapshot(&snapshot);
    static char selected[65];
    if(requested_owner[0]){for(int i=0;i<snapshot.count;++i)if(!strcmp(snapshot.mods[i].id,requested_owner)&&!strcmp(snapshot.mods[i].page_id,requested_page))snprintf(selected,sizeof selected,"%s",requested_owner);requested_owner[0]=0;}
    // Down from the menu's tabs (above this page, in the menu's own window) goes to the library's picked row, as a tab
    // switch does. ImGui's own move would end on the menu's Continue button: the library rows sit in a box of their
    // own, a second child level, whose rows scrolled out of view ImGui doesn't clip from the search (ui/menu.cpp, the
    // page's NavFlattened child).
    // Only while something on the page can take the focus (last frame's count): else ImGui's own move goes on to the
    // menu's buttons below.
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
        if(library(scale,focus_first))focus_first=false;
        ImGui::Spacing();opt_section(menu_text(UI_MODS_LUA));
        if(!snapshot.count)ImGui::TextWrapped("%s",menu_text(UI_MODS_NO_LUA));
    }
    int index=0;for(int i=0;i<snapshot.count;++i)if(!strcmp(selected,snapshot.mods[i].id))index=i;
    if(snapshot.count)snprintf(selected,sizeof selected,"%s",snapshot.mods[index].id);
    {
        if(snapshot.count&&ImGui::BeginTable("##mods_columns",2,ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("##mod_list",ImGuiTableColumnFlags_WidthFixed,260*scale);
            ImGui::TableSetupColumn("##mod_settings",ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();
            for(int i=0;i<snapshot.count;++i) {
                const ModView &mod=snapshot.mods[i];ImGui::PushID(mod.id);
                if(ImGui::Selectable(mod.name[0]?mod.name:mod.id,i==index)) {
                    if(index!=i){mod_ui_interaction(0);mod_ui_interaction(1);mod_ui_snapshot(&snapshot);}
                    index=i;snprintf(selected,sizeof selected,"%s",mod.id);
                }
                if(focus_first && i==index)focus_here();   // the tab's first focus, as the other tabs' first row
#ifdef XCX_MOD_UI_TESTING
                mods_row_low[i]=ImGui::GetItemRectMin();mods_row_high[i]=ImGui::GetItemRectMax();
#endif
                ImGui::TextDisabled("%s",status_name(mod.status));ImGui::Spacing();ImGui::PopID();
            }
            ImGui::TableNextColumn();const ModView &mod=snapshot.mods[index];ImGui::PushID(mod.id);
            ImGui::TextUnformatted(mod.name[0]?mod.name:mod.id);ImGui::TextDisabled("%s  %s",mod.id,mod.version);
            {   // its status line (mod_status.h), as the library row's: only while the mod runs
                char status[MOD_STATUS_TEXT];
                if(mod.status==MOD_LOADED&&mod_status_line(mod.id,status,sizeof status)){
                    ImGui::PushTextWrapPos(0);ImGui::TextDisabled("%s",status);ImGui::PopTextWrapPos();
#ifdef XCX_MOD_UI_TESTING
                    snprintf(lua_page_status,sizeof lua_page_status,"%s",status);
#endif
                }
            }
            ImGui::Text("Status: %s",status_name(mod.status));
            if(mod.diagnostic[0])ImGui::TextWrapped("%s",mod.diagnostic);
            if(mod.title[0]) {ImGui::Separator();ImGui::TextUnformatted(mod.title);}
            ImGui::BeginDisabled(mod.status!=MOD_LOADED);
            for(int i=0;i<mod.field_count;++i) {
                const ModField &f=mod.fields[i];ImGui::PushID(f.id);ImGui::TextUnformatted(f.label);
                bool changed=false;int value=f.value;
                ImGui::SetNextItemWidth(-1);
                if(f.type==MOD_BOOL) {bool checked=value!=0;changed=ImGui::Checkbox("##value",&checked);value=checked;}
                else if(f.type==MOD_INTEGER)changed=ImGui::SliderInt("##value",&value,f.minimum,f.maximum,"%d",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_NoInput);
                else if(f.type==MOD_ENUM && ImGui::BeginCombo("##value",f.options[value].label)) {
                    for(int j=0;j<f.option_count;++j) {ImGui::PushID(f.options[j].id);if(ImGui::Selectable(f.options[j].label,j==value)){value=j;changed=true;}if(j==value)ImGui::SetItemDefaultFocus();ImGui::PopID();}
                    ImGui::EndCombo();
                }
#ifdef XCX_MOD_UI_TESTING
                if(mods_widget_count<128) {ModsWidget &w=mods_widgets[mods_widget_count++];w.id=GImGui->LastItemData.ID;w.window=ImGui::GetCurrentWindow();w.low=ImGui::GetItemRectMin();w.high=ImGui::GetItemRectMax();snprintf(w.mod,sizeof w.mod,"%s",mod.id);snprintf(w.field,sizeof w.field,"%s",f.id);}
#endif
                if(changed) {
                    ModAction a={};a.generation=snapshot.generation;a.session=snapshot.session;a.type=f.type;a.value=value;
                    snprintf(a.mod,sizeof a.mod,"%s",mod.id);snprintf(a.field,sizeof a.field,"%s",f.id);rt_mods_ui_submit(&a);
                }
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if(mod.save_note[0])ImGui::TextWrapped("%s",mod.save_note);
            if(mod.persistence_dirty && mod.field_count) {
                ImGui::BeginDisabled(mod.status!=MOD_LOADED);
                if(ImGui::Button("Retry save")) {
                    // A same-value action retries the complete page without repeating Lua events.
                    const ModField &f=mod.fields[0];ModAction a={};a.generation=snapshot.generation;a.session=snapshot.session;a.type=f.type;a.value=f.value;
                    snprintf(a.mod,sizeof a.mod,"%s",mod.id);snprintf(a.field,sizeof a.field,"%s",f.id);rt_mods_ui_submit(&a);
                }
#ifdef XCX_MOD_UI_TESTING
                mods_retry_visible=true;mods_retry_low=ImGui::GetItemRectMin();mods_retry_high=ImGui::GetItemRectMax();
#endif
                ImGui::EndDisabled();
            }
            if(mod.button_count){
                ImGui::Separator();ImGui::PushID("actions");bool provider_buttons=false;
                for(int i=0;i<mod.button_count;++i){const ModButton &button=mod.buttons[i];provider_buttons|=button.provider!=0;ImGui::PushID(button.id);
                    ImGui::BeginDisabled(mod.status!=MOD_LOADED||!button.enabled||(button.provider&&(!mod.provider_available||mod.provider_pending)));
                    if(ImGui::Button(button.label)){ModIntent a={};a.generation=snapshot.generation;a.session=snapshot.session;snprintf(a.mod,sizeof a.mod,"%s",mod.id);snprintf(a.action,sizeof a.action,"%s",button.id);rt_mods_ui_intent(&a);}
#ifdef XCX_MOD_UI_TESTING
                    if(mods_button_count<MOD_BUTTON_MAX){mods_button_id[mods_button_count]=GImGui->LastItemData.ID;mods_button_window[mods_button_count]=ImGui::GetCurrentWindow();mods_button_low[mods_button_count]=ImGui::GetItemRectMin();mods_button_high[mods_button_count++]=ImGui::GetItemRectMax();}
#endif
                    ImGui::EndDisabled();ImGui::PopID();
                }
                ImGui::PopID();
                if(mod.provider_pending)ImGui::Text("Pending work: %d",mod.provider_pending);
                if(provider_buttons&&mod.provider_note[0])ImGui::TextWrapped("%s",mod.provider_note);
            }
            if(mod.ui_status[0])ImGui::TextWrapped("%s",mod.ui_status);
            if(snapshot.pending)ImGui::TextDisabled("Applying settings...");
            if(snapshot.notice[0])ImGui::TextWrapped("%s",snapshot.notice);
            ImGui::Separator();ImGui::TextWrapped("Package and enable/disable changes take effect after restart.");
            ImGui::PopID();ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    can_focus=snapshot.count>0||library_focusable();
    if(first_try){   // held when the focus is now in this page, else tried again next frame
        ImGuiWindow *nav=GImGui->NavWindow;
        bool held=GImGui->NavId&&nav&&strstr(nav->Name,"##mods_page");
        first_frames=held?0:first_frames-1;
    }
    if(TEST_HOOKS_ON())nav_trace("end",false);
}
