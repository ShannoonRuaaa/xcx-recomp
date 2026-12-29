#define XCX_MOD_UI_TESTING
#include "../runtime/ui/mods_page.cpp"
#define controller_keyboard_checks accepted_controller_keyboard_checks
#include "controller_keyboard_check.cpp"
#undef controller_keyboard_checks
static int mods_checks,mods_failures;
static void verify(bool yes,const char *name) {++mods_checks;if(!yes){++mods_failures;printf("FAIL Mods: %s\n",name);}}
static void mods_frame() {
    ImGui::NewFrame();layout_menu(1280,720,0.8f);ImGui::Render();
}
extern "C" int controller_keyboard_checks(void) {
    int prior=accepted_controller_keyboard_checks();
    ImGui::CreateContext();ImGuiIO &io=ImGui::GetIO();io.DisplaySize=ImVec2(1280,720);io.DeltaTime=1.0f/60;io.IniFilename=nullptr;io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard|ImGuiConfigFlags_NavEnableGamepad;io.Fonts->Build();
    mod_ui_reset("");
    ModView a={};strcpy(a.id,"alpha");strcpy(a.name,"Alpha Workshop");strcpy(a.version,"0.1.0");strcpy(a.title,"Alpha settings");a.status=MOD_LOADED;a.field_count=3;
    const char *ids[]={"hints","strength","theme"};for(int i=0;i<3;++i){ModField &f=a.fields[i];strcpy(f.id,ids[i]);strcpy(f.label,ids[i]);f.type=i+1;f.maximum=i==1?100:1;f.value=0;}
    a.fields[2].option_count=2;strcpy(a.fields[2].options[0].id,"calm");strcpy(a.fields[2].options[0].label,"Calm");strcpy(a.fields[2].options[1].id,"bright");strcpy(a.fields[2].options[1].label,"Bright");mod_ui_publish(&a);
    ModView b=a;strcpy(b.id,"beta");strcpy(b.name,"Beta Preferences");mod_ui_publish(&b);
    g_text.store(0);g_open.store(1);g_tab=TAB_MODS;g_tab_request=TAB_MODS;g_focus_page=TAB_MODS;
    // The settings, buttons and Retry save of a Lua mod are on its mod catalog page (ui/catalog_page.cpp),
    // checked in game (Scratch/toolkit/catalog_page_shot.ps1 on the Hello workshop); the queue rules stay checked here.
    // The catalog page turns the Lua settings' input on while it shows a Lua mod (mod_ui_interaction(1)); here by hand.
    mods_frame();mods_frame();mod_ui_interaction(1);
    ModAction action={};strcpy(action.mod,"alpha");strcpy(action.field,"hints");
    ModSnapshot *snapshot=new ModSnapshot;mod_ui_snapshot(snapshot);action.generation=snapshot->generation;action.session=snapshot->session;action.type=MOD_BOOL;action.value=1;
    verify(mod_ui_submit(&action)==1,"queued action accepted while page active");
    menu_text_begin("Interruption","",10,0,0,0);mod_ui_snapshot(snapshot);verify(snapshot->pending==0,"text entry cancels pending Mods actions");verify(menu_text_active()!=0,"existing editor retains priority");
    g_text.store(0);g_open.store(1);g_tab_request=TAB_MODS;mods_frame();mods_frame();mod_ui_interaction(1);
    a.status=MOD_FAULTED;strcpy(a.diagnostic,"test fault");mod_ui_publish(&a);mods_frame();mod_ui_snapshot(snapshot);action.generation=snapshot->generation;action.session=snapshot->session;
    verify(!mod_ui_submit(&action),"faulted settings reject actions");
    a.status=MOD_LOADED;mod_ui_publish(&a);mods_frame();mod_ui_snapshot(snapshot);action.generation=snapshot->generation;action.session=snapshot->session;
    verify(mod_ui_submit(&action)!=0,"renderer cleanup setup action");menu_vk_release();mod_ui_snapshot(snapshot);verify(snapshot->pending==0,"renderer release cancels pending actions");
    g_open.store(1);mod_ui_interaction(1);mod_ui_snapshot(snapshot);action.generation=snapshot->generation;action.session=snapshot->session;mod_ui_submit(&action);set_open(0);mod_ui_snapshot(snapshot);verify(snapshot->pending==0,"menu close cancels pending actions");
    // Action widgets use their own FIFO and keep close/text ownership independent of native work.
    g_open.store(1);g_tab_request=TAB_MODS;a.status=MOD_LOADED;a.provider_available=1;a.button_count=2;
    for(int i=0;i<2;++i){snprintf(a.buttons[i].id,sizeof a.buttons[i].id,"action%d",i);snprintf(a.buttons[i].label,sizeof a.buttons[i].label,"Run action %d",i);a.buttons[i].enabled=1;a.buttons[i].provider=1;}
    mod_ui_publish(&a);mods_frame();mods_frame();ModIntent intent={};
    a.provider_pending=1;mod_ui_publish(&a);mods_frame();
    set_open(0);mod_ui_snapshot(snapshot);verify(snapshot->mods[0].provider_pending==1 && !g_open.load(),"close stays responsive and retains accepted native pending state");
    a.provider_pending=0;g_open.store(1);g_tab_request=TAB_MODS;mod_ui_publish(&a);mods_frame();mods_frame();mod_ui_snapshot(snapshot);intent.generation=snapshot->generation;intent.session=snapshot->session;strcpy(intent.mod,"alpha");strcpy(intent.action,"action0");
    int accepted=0;for(int i=0;i<32;++i)accepted+=mod_ui_intent_submit(&intent);verify(accepted==32&&!mod_ui_intent_submit(&intent),"side-effect intents are FIFO and never settings-coalesced");
    menu_text_begin("Priority","",8,0,0,0);mod_ui_snapshot(snapshot);verify(snapshot->intent_pending==0,"text entry cancels unaccepted action intents");g_text.store(0);g_open.store(1);mods_frame();mods_frame();mod_ui_interaction(1);
    mod_ui_snapshot(snapshot);intent.generation=snapshot->generation;intent.session=snapshot->session;verify(mod_ui_intent_submit(&intent),"fresh action admitted after text entry");menu_vk_release();mod_ui_snapshot(snapshot);verify(snapshot->intent_pending==0,"renderer loss cancels unaccepted action intents");
    g_open.store(1);mod_ui_interaction(1);mod_ui_snapshot(snapshot);intent.generation=snapshot->generation;intent.session=snapshot->session;ModIntent stale=intent;stale.session--;verify(!mod_ui_intent_submit(&stale),"stale UI epoch rejects side effects");
    verify(mod_ui_intent_submit(&intent),"old page intent queued before selection change");
    // Registered native entries open the Mods tab, which opens the mod's catalog page (mods_page.cpp open_requested);
    // lifetime epochs never retain guest objects.
    strcpy(a.page_id,"page");a.status=MOD_LOADED;mod_ui_publish(&a);mod_menu_reset();mod_menu_support(1);ModMenuEntry entry={};strcpy(entry.owner,"alpha");strcpy(entry.entry,"entry");strcpy(entry.page,"page");strcpy(entry.label,"Example");verify(!mod_menu_register(&entry),"native menu slot accepts owned entry");
    for(int repeat=0;repeat<3;++repeat){set_open(0);g_registered_epoch=0;verify(mod_menu_request(),"registered page request admitted repeatedly");bool opened=false;registered_route(opened,false);verify(opened&&g_open.load()&&g_tab_request==TAB_MODS,"native request opens existing Mods tab");mods_frame();set_open(0);opened=false;registered_route(opened,false);verify(!g_registered_epoch,"Back clears shortcut lifetime without guest reconstruction");}
    verify(mod_menu_request(),"request before destruction");mod_menu_invalidate();bool opened=false;registered_route(opened,false);verify(!opened,"destruction cancels pending open");
    mod_menu_request();registered_route(opened,false);a.status=MOD_FAULTED;mod_ui_publish(&a);registered_route(opened,false);verify(!opened&&!g_open.load(),"owner fault closes shortcut safely");
    a.status=MOD_LOADED;mod_ui_publish(&a);mod_menu_request();registered_route(opened,true);verify(!opened,"text entry wins over menu request");mod_menu_request();menu_vk_release();registered_route(opened,false);verify(!opened,"renderer release cancels menu request");mod_menu_support(-1);mod_menu_invalidate();verify(!strcmp(mod_menu_register(&entry),"unavailable"),"renderer unavailability is explicit");
    mod_ui_shutdown();verify(!mod_ui_intent_submit(&intent),"shutdown rejects side-effect intents");verify(!mod_ui_submit(&action),"teardown rejects stale actions");delete snapshot;
    ImGui::DestroyContext();printf("Mods UI: %d checks, %d failures\n",mods_checks,mods_failures);return prior || mods_failures;
}
