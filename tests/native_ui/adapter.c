// Synthetic fixture for the native Online-screen hooks: a fake squad screen view, a scripted pad and a recording rt_call.
// No game bytes and no generated code; only the adapter, the registry and the intent queue are real.
#include "host.h"
#include "message_text.h"
#include "mod_native_ui.h"
#include "mod_settings.h"
#include "platform/platform.h"
#include "swkbd.h"
#include "ui_text.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
volatile int g_fnprof;const char rt_game_name[]="2.0.0";
void fnprof_hit(uint64_t a,uint64_t b,uint64_t c){(void)a;(void)b;(void)c;}
void rt_dispatch(Cpu *c){(void)c;abort();}
// The Online routing (runtime/online_route.c) is not linked: the fixture sets the Online mode and who owns each option. set_routes also does
// what rt_boot does once the route is set (rt_native_ui_route_read), so every case starts from a route the adapter has read.
static int route_table[OPT_COUNT],mode_now;int online_owner(int opt){return opt>=0&&opt<OPT_COUNT?route_table[opt]:OWN_GAME;}int online_mode(void){return mode_now;}
static RtLoaded main_mod={"main",0x7000000000ull,0x3000000ull,0,0,0,0,0,0};const RtLoaded *ldr_module(int i){return i==0?&main_mod:NULL;} // the answer table's view of main
static int ext_on_now;int online_ext_on(void){return ext_on_now;} // the one session flag: the add-on's online_ext_session (sim_online.c is not linked)
static unsigned ext_gen_now;unsigned online_ext_generation(void){return ext_gen_now;} // and its session number: one more at each session's start
static void session_begins(void){ext_on_now=1;ext_gen_now++;}
static void set_routes(int quick,int friends,int create,int passcode){route_table[OPT_QUICK]=quick;route_table[OPT_FRIENDS]=friends;route_table[OPT_CREATE]=create;route_table[OPT_PASSCODE]=passcode;rt_native_ui_route_read();}
static char rows_log[200];static unsigned rows_logs;
void rt_log(const char *s,...){if(!strncmp(s,"native ui: message rows found",29)){va_list ap;va_start(ap,s);vsnprintf(rows_log,sizeof rows_log,s,ap);va_end(ap);rows_logs++;}} // the row search's line, to see which rows it looked for
static uint64_t fake_now=1000;uint64_t kern_now_ns(void){return fake_now;} // the toast hold is real time; the fixture moves it by hand
#define TOAST_NS 4000000000ull
uint32_t mem_query(uint64_t p,RtMemoryInfo *i){i->base=p&~0xfffull;i->size=0x1000;i->perm=3;return 0;}
extern uint64_t (*rt_native_ui_read64)(uint64_t);
static int no_holder; // 1: the dialog holder word reads 0, so no busy window can open
static uint64_t load_squad_now;uint64_t sim_online_load_squad(void){return load_squad_now;} // the squad screen the load's prompt opened (sim_online.c is not linked)
static uint64_t fake_guest_word(uint64_t a){return a==0x7001d55a10ull?0x6000:a==0x6000?0x6100:a==0x7001dfb000ull+0x608?0x7777:a==0x7001dc1410ull?(no_holder?0:0x1234):a==0x7001d54000ull+0xe40?0x5000:a==0x5000?0x9999:0;} // the dialog holder, and the message manager behind two pointers
static unsigned wakes;static void wake(void){wakes++;}
// A fake guest heap holding the message table's spare rows (the adapter searches it instead of the address space).
extern int (*rt_native_ui_next_region)(uint64_t,uint64_t *,uint64_t *);
static _Alignas(4096) uint8_t fake_heap[8192];static unsigned region_calls;
static int fake_region(uint64_t after,uint64_t *b,uint64_t *s){region_calls++;uint64_t lo=(uint64_t)fake_heap,hi=lo+sizeof fake_heap;if(after>=hi)return 0;*b=after>lo?after:lo;*s=hi-*b;return 1;}
// Two synthetic BDAT tables of the shape message_text.h looks for (made-up strings, no game text): the main table with the pool rows and
// the timer label row, the notice table with the toast row. The rows have the lengths of the real rows and the helpers are told each
// row's ID, length and hash. A string "neighbour" follows the last string of the main table.
static uint64_t row_pos[MESSAGE_ROWS];static char fake_original[MESSAGE_ROWS][MESSAGE_ORIGINAL_MAX];
static size_t put_u32(uint8_t *p,uint32_t v){memcpy(p,&v,4);return 4;}
// A table at `t` with `rows` rows (first ID 1) whose row `ids[i]` has string `strs[i]`; returns the table's size and each string's offset.
static size_t build_table(uint8_t *t,uint32_t rows,unsigned n,const uint32_t *ids,const char *const *strs,uint32_t *off,const char *tail){
 uint32_t str_off=64+rows*10,at=1;memset(t,0,str_off);memcpy(t,"BDAT",4);put_u32(t+4,0x3004);put_u32(t+8,3);put_u32(t+12,rows);put_u32(t+16,1);
 put_u32(t+24,48);put_u32(t+32,64);put_u32(t+36,10);put_u32(t+40,str_off);t[48]=9;t[51]=2;t[54]=7;t[str_off]=0;
 for(unsigned i=0;i<n;++i){off[i]=at;memcpy(t+str_off+at,strs[i],strlen(strs[i])+1);put_u32(t+64+(ids[i]-1)*10+6,at);at+=(uint32_t)strlen(strs[i])+1;}
 if(tail){memcpy(t+str_off+at,tail,strlen(tail)+1);at+=(uint32_t)strlen(tail)+1;}
 put_u32(t+44,at);return str_off+at;}
static void stock_table(void){
 static const unsigned lens[MESSAGE_ROWS]={78,102,75,46,13};static const uint32_t main_ids[4]={2,3,4,5},notice_ids[1]={3};static const unsigned main_rows[4]={0,1,2,MESSAGE_LABEL_ROW};
 memset(fake_heap,0,sizeof fake_heap);message_text_test_table(MESSAGE_TABLE_MAIN,8,1);message_text_test_table(MESSAGE_TABLE_NOTICE,6,1);
 for(unsigned k=0;k<MESSAGE_ROWS;++k){memset(fake_original[k],'a'+(int)k,lens[k]);fake_original[k][lens[k]]=0;memcpy(fake_original[k],"row ",4);fake_original[k][4]='0'+(char)k;
  message_text_test_row(k,k==MESSAGE_TOAST_ROW?MESSAGE_TABLE_NOTICE:MESSAGE_TABLE_MAIN,k==MESSAGE_TOAST_ROW?notice_ids[0]:k==MESSAGE_LABEL_ROW?main_ids[3]:main_ids[k],lens[k],message_text_hash((const uint8_t *)fake_original[k],lens[k]));}
 const char *notice_strs[1]={fake_original[MESSAGE_TOAST_ROW]},*main_strs[4]={fake_original[0],fake_original[1],fake_original[2],fake_original[MESSAGE_LABEL_ROW]};
 uint32_t off[4],noff[1];uint8_t *nt=fake_heap+16;size_t nsize=build_table(nt,6,1,notice_ids,notice_strs,noff,NULL);
 uint8_t *mt=fake_heap+16+((nsize+15)&~(size_t)15);build_table(mt,8,4,main_ids,main_strs,off,"neighbour");
 uint32_t str_off=64+8*10;row_pos[MESSAGE_TOAST_ROW]=(uint64_t)(nt+64+6*10+noff[0]);
 for(unsigned i=0;i<4;++i)row_pos[main_rows[i]]=(uint64_t)(mt+str_off+off[i]);}
static int row_says(unsigned k,const char *text){return message_text_holds((const uint8_t *)(uintptr_t)row_pos[k],fake_original[k],message_text_row(k)->lang[0].length,text);}
int rt_native_ui_capable(void);int rt_native_ui_hook(unsigned,Cpu *);
// A fake add-on (runtime/online_route.c's online_addon() returns it through tests/native_ui/addon_steps.c). Each handler records its call and
// returns fake_ret[card] (1 friends, 2 create, 3 join); -1 acts like the real add-on behind the Lua registration: it hands the card to the mod's
// mapped action and answers 2 (pending) when the mod accepted it, else 0. A create that answers 1 fills in fake_pass.
extern const OnlineAddon *addon_test_override;
extern const OnlineAddon *addon_test_seen(void);
extern void addon_test_forget(void);
static int fake_ret[4]={-1,-1,-1,-1},fake_cap;static unsigned fake_calls[4],fake_leaves;static char fake_text[ONLINE_ADDON_PASSCODE_MAX+1],fake_pass[16]="31337";
static int fake_friends(void){fake_calls[1]++;return fake_ret[1]<0?(mod_native_ui_confirm(MOD_NATIVE_PLAY_WITH_FRIENDS)?2:0):fake_ret[1];}
static unsigned fake_wait; // the open wait's number as the last create or join read it
static int fake_self=-1; // 0 or 1: create and join report that answer themselves with online_addon_report, before they return
static int fake_create(char *code,int cap){fake_calls[2]++;fake_wait=online_addon_wait();if(fake_self>=0)online_addon_report(fake_wait,fake_self,NULL);fake_cap=cap;if(fake_ret[2]==1)snprintf(code,16,"%s",fake_pass);return fake_ret[2]<0?(mod_native_ui_confirm(MOD_NATIVE_CREATE_PRIVATE)?2:0):fake_ret[2];}
static int fake_join(const char *code){fake_calls[3]++;fake_wait=online_addon_wait();if(fake_self>=0)online_addon_report(fake_wait,fake_self,NULL);snprintf(fake_text,sizeof fake_text,"%s",code);return fake_ret[3]<0?(mod_native_ui_confirm(MOD_NATIVE_PLAY_PRIVATE)?2:0):fake_ret[3];}
static void fake_leave(void){fake_leaves++;mod_native_ui_confirm(MOD_NATIVE_LEAVE);}
static const OnlineAddon fake_addon={.size=sizeof(OnlineAddon),.name="fake",.options=(1u<<OPT_FRIENDS)|(1u<<OPT_CREATE)|(1u<<OPT_PASSCODE),.create=fake_create,.join=fake_join,.friends=fake_friends,.leave=fake_leave};
static unsigned fake_starts;static void fake_start(void){fake_starts++;}
static unsigned toast_posts;static uint64_t toast_manager,toast_id;
static unsigned busy_ons,busy_offs; // the game's busy window: each open and close
// The details screen's guest calls and the clipboard.
static unsigned status_reads,status_clears; // the notice manager's status read (0x928744) and set (0x928734): only the details screen's hooks make them
static unsigned details_opens,status_calls,label_calls;static int open_mode=-9;static char open_text[80],status_text[16],label_text[16],clip[80];static unsigned clip_calls;
static char variant_text[16];static uint64_t pane_name; // the text variant and the pane name of the last lookup: the text setter writes one into the other
int plat_clipboard_set(const char *u){snprintf(clip,sizeof clip,"%s",u);clip_calls++;return 1;}
// The passcode entry: the adapter starts text_entry_run on a thread of its own. The fixture starts none; it keeps the thread's function and runs it
// when a case has the player answer (player_answers), so "the entry is open" is the time before that call.
static void (*entry_fn)(void *);static void *entry_arg;static unsigned spawns,blocks_on,blocks_off;
static int entry_confirmed,entry_max,entry_min,entry_game_presents;static const char *entry_text;
int plat_thread_spawn(PlatThreadFn fn,void *arg,const char *name,size_t stack){(void)name;(void)stack;if(entry_fn)return 0;entry_fn=fn;entry_arg=arg;spawns++;return 1;}
void input_block(int on){if(on)blocks_on++;else blocks_off++;}
// The prompt is the menu language's text for UI_NATIVE_JOIN_CODE_PROMPT: the fixture's menu language answers a non-ASCII text, to see it cross as UTF-16.
static const char *menu_prompt="Join \xc3\xa9\xe5\x8a\xa0";static uint16_t entry_prompt[0x101];
static const char *menu_label="In squad";const char *menu_text(UiTextId id){return id==UI_NATIVE_JOIN_CODE_PROMPT?menu_prompt:"";} // the label is the game's language (ui_text), not the menu's
static int kept_out;int online_kept_out(int mode){return kept_out&&mode==ONLINE_COOP;} // a mod that is not for co-op runs
const char *ui_text(UiTextId id){return id==UI_NATIVE_IN_SQUAD_LABEL?menu_label:id==UI_COOP_KEPT_OUT?"Not with this mod.":id==UI_COOP_KEPT_OUT_TOAST?"Not now.":"";}
size_t swkbd_utf8_to_utf16(const char *s,uint16_t *out,size_t cap){size_t k=0;for(const unsigned char *p=(const unsigned char *)s;*p&&k<cap;){if(*p<0x80){out[k++]=*p++;}else if(*p<0xe0){out[k++]=(uint16_t)(((p[0]&0x1f)<<6)|(p[1]&0x3f));p+=2;}else{out[k++]=(uint16_t)(((p[0]&0x0f)<<12)|((p[1]&0x3f)<<6)|(p[2]&0x3f));p+=3;}}return k;}
int text_entry_run(const SwkbdRequest *req,uint16_t *out,size_t cap,size_t *n){memcpy(entry_prompt,req->prompt,sizeof entry_prompt);entry_max=req->max_len;entry_min=req->min_len;entry_game_presents=req->game_presents;size_t len=strlen(entry_text),k=len<cap?len:cap;for(size_t i=0;i<k;++i)out[i]=(uint8_t)entry_text[i];*n=k;return entry_confirmed;}
static int player_answers(int confirmed,const char *text){if(!entry_fn)return 0;entry_confirmed=confirmed;entry_text=text;void (*f)(void *)=entry_fn;void *a=entry_arg;entry_fn=NULL;f(a);return 1;}
static uint16_t start_row;static unsigned start_calls;
static uint32_t pad;static unsigned pad_reads,animations,answer_polls,answer_consumed,reroutes,unselects;static uint64_t animated_component;static int32_t dialog_answer;
uint64_t rt_call(Cpu *c,uint64_t fn,int n,...){
 (void)c;(void)n;
 if(fn==0x7000000000ull+0x40b93c){pad_reads++;return pad;}
 if(fn==0x7000000000ull+0x55faf4){animations++;return 0;}
 if(fn==0x7000000000ull+0x717460){reroutes++;return 0;} // the game's own handler answering as second card
 if(fn==0x7000000000ull+0x55f8d4){unselects++;return 0;} // the first card's press animation, undone
 if(fn==0x7000000000ull+0x928f20){va_list ap;va_start(ap,n);toast_manager=va_arg(ap,uint64_t);toast_id=va_arg(ap,uint64_t);va_end(ap);toast_posts++;return 0;}
 if(fn==0x7000000000ull+0x92a0d4){answer_polls++;return (uint32_t)dialog_answer;}
 if(fn==0x7000000000ull+0x92a0a4){answer_consumed++;return 0;}
 if(fn==0x7000000000ull+0x40f1dc||fn==0x7000000000ull+0x40f1ec){va_list ap;va_start(ap,n);uint64_t held=va_arg(ap,uint64_t);va_end(ap);
  assert(held&&held==fake_guest_word(0x7001dc1410ull)); // every call is handed the holder the adapter read (the game's accessors reload it and ignore the argument)
  if(fn==0x7000000000ull+0x40f1dc){assert(busy_ons==busy_offs);busy_ons++;}else{assert(busy_ons==busy_offs+1);busy_offs++;} // on only when off, off only when on
  return 0;}
 if(fn==0x7000000000ull+0x8f09a8){va_list ap;va_start(ap,n);(void)va_arg(ap,uint64_t);open_mode=(int)va_arg(ap,uint64_t);snprintf(open_text,sizeof open_text,"%s",(const char *)(uintptr_t)va_arg(ap,uint64_t));va_end(ap);details_opens++;return 0;}
 if(fn==0x7000000000ull+0x928744){status_reads++;return 0;}
 if(fn==0x7000000000ull+0x928734){status_clears++;return 0;}
 if(fn==0x7000000000ull+0x8f0c84||fn==0x7000000000ull+0x926058||fn==0x7000000000ull+0x926214)return 0;
 if(fn==0x7000000000ull+0x9262cc){va_list ap;va_start(ap,n);(void)va_arg(ap,uint64_t);snprintf(variant_text,sizeof variant_text,"%s",(const char *)(uintptr_t)va_arg(ap,uint64_t));va_end(ap);return 0;}
 if(fn==0x7000000000ull+0x55f16c){va_list ap;va_start(ap,n);(void)va_arg(ap,uint64_t);pane_name=va_arg(ap,uint64_t);va_end(ap);return 0x4242;}
 if(fn==0x7000000000ull+0x915110)return 0x4242;
 if(fn==0x7000000000ull+0x342d24){va_list ap;va_start(ap,n);assert(va_arg(ap,uint64_t)==0x6100);va_end(ap);return 0x7100;} // the main message table, from the manager behind 0x7001d55a10
 if(fn==0x7000000000ull+0x917160){va_list ap;va_start(ap,n);(void)va_arg(ap,uint64_t);const uint8_t *m=(const uint8_t *)(uintptr_t)va_arg(ap,uint64_t);va_end(ap); // the Start button's text: {table, row}
  assert(pane_name==0x7000000000ull+0x17b9feb);uint64_t t;memcpy(&t,m,8);assert(t==0x7100);memcpy(&start_row,m+8,2);start_calls++;return 0;}
 if(fn==0x7000000000ull+0x9172a0){ // the countdown pane or the timer label's
  if(pane_name==0x7000000000ull+0x1784196){snprintf(status_text,sizeof status_text,"%s",variant_text);status_calls++;}
  else{assert(pane_name==0x7000000000ull+0x17ca38f);snprintf(label_text,sizeof label_text,"%s",variant_text);label_calls++;}
  return 0;}
  abort();
}
static _Alignas(4096) uint8_t view_page[4096];
static void publish(int status){ModView v={0};strcpy(v.id,"alpha");v.status=status;v.button_count=4;strcpy(v.buttons[0].id,"host");v.buttons[0].enabled=1;strcpy(v.buttons[1].id,"join");v.buttons[1].enabled=1;strcpy(v.buttons[2].id,"start");v.buttons[2].enabled=1;strcpy(v.buttons[3].id,"leave");v.buttons[3].enabled=1;mod_ui_publish(&v);}
static int hook(unsigned id,uint64_t caller,uint64_t x0,uint64_t x1,uint64_t *result){Cpu c={0};c.x[0]=x0;c.x[1]=x1;c.x[30]=caller;c.x[0]=x0;int r=rt_native_ui_hook(id,&c);if(result)*result=c.x[0];return r;}
static int online_input(unsigned selected,uint64_t caller,uint64_t *result){
 Cpu c={0};ST32((uint64_t)view_page+0x90,selected);c.x[19]=(uint64_t)view_page;c.x[30]=caller;int r=rt_native_ui_hook(1,&c);*result=c.x[0];return r;
}
static int state_hook(uint64_t caller){Cpu c={0};c.x[0]=(uint64_t)view_page;c.x[30]=caller;return rt_native_ui_hook(5,&c);}
static unsigned view_state(void){return LD8((uint64_t)view_page+0x94);}
// The failure window's message post: the hook never answers, it may only rewrite the id at +8 of the argument.
static unsigned post_message(uint64_t caller,unsigned id){uint64_t arg=(uint64_t)view_page+0x200;ST16(arg+8,id);Cpu c={0};c.sp=arg-0x348;c.x[1]=arg;c.x[30]=caller;assert(!rt_native_ui_hook(6,&c));return LD16(arg+8);} // the argument is a local of the caller's frame
#define OPEN_WAIT online_addon_wait() // the open wait's number, 0 when none is open
static unsigned confirms,last_wait; // accepted Confirms, each queues one native intent and wakes the worker once; the wait number that intent carries
static int typed(unsigned state){return state!=0xe||(view_state()==0x12&&player_answers(1,"4242")&&state_hook(0x7000000000ull+0x71631c));} // the join dialog opens the passcode entry: the player types a code
static int confirm_option(unsigned state){ST8((uint64_t)view_page+0x94,state);dialog_answer=1;ModIntent i;int ok=state_hook(0x7000000000ull+0x71631c)&&typed(state)&&view_state()==(state==0xb?0xcu:0xfu)&&mod_ui_intent_pop(&i);if(ok){confirms++;last_wait=i.wait;}return ok;}
// Confirms the option, reports a failure with the text (NULL: none) and returns the id the failure window ends up posting.
static unsigned fail_with(unsigned state,const char *text){assert(confirm_option(state));assert(mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,text));assert(state_hook(0x7000000000ull+0x71631c)&&view_state()==0x17);return post_message(0x7000000000ull+0x716cb8,0x12f5);}
static int input(unsigned selected,uint32_t buttons,uint64_t caller){
 Cpu c={0};ST32((uint64_t)view_page+0x90,selected);pad=buttons;c.x[0]=(uint64_t)view_page;c.x[30]=caller;return rt_native_ui_hook(4,&c);
}
// A Confirm press on a card, then the button released again (the hook swallows a held Confirm).
static int press(unsigned card){int r=input(card,4,0x7000000000ull+0x716338);input(card,0,0x7000000000ull+0x716338);return r;}
// Confirms the Create or Join dialog with the fake add-on answering: the view moves to its wait state (0xc or 0xf).
static int confirm_option_fake(unsigned state){ST8((uint64_t)view_page+0x94,state);dialog_answer=1;return state_hook(0x7000000000ull+0x71631c)&&typed(state)&&view_state()==(state==0xb?0xcu:0xfu);}
#define B 0x7000000000ull
// Every squad screen hook declines at its own call site, and nothing reads the pad or the dialog.
static int nothing_answers(void){
 uint64_t r;unsigned reads=pad_reads,polls=answer_polls,on=busy_ons,off=busy_offs;
 int ok=!hook(1,B+0x78b8e4,0,0,&r)&&!hook(1,B+0x6afef4+4,0,0,&r)&&!online_input(2,B+0x7174a4,&r)&&!hook(2,B+0x78bab4,0,0,&r)&&!hook(3,B+0x71632c,0,0,&r);
 ok=ok&&!input(2,4,B+0x716338)&&!input(0,4,B+0x716338)&&!input(1,4,B+0x716338)&&pad_reads==reads;input(0,0,B+0x716338);
 ST8((uint64_t)view_page+0x94,0xb);dialog_answer=1;ok=ok&&!state_hook(B+0x71631c)&&view_state()==0xb&&answer_polls==polls;ST8((uint64_t)view_page+0x94,0);
 return ok&&busy_ons==on&&busy_offs==off;} // and the game's busy window is neither opened nor closed
// The join card's passcode entry. Each case opens it from the join dialog (state 0xe), lets the player answer or not, and polls the state hook as the
// game thread does once per frame. fake_ret[3]=2: the add-on's join is pending, so the view waits in 0xf.
#define STATE_HOOK 0x7000000000ull+0x71631c
static int open_entry(void){ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;return state_hook(STATE_HOOK)&&view_state()==0x12;}
static int poll_state(void){return state_hook(STATE_HOOK);}
static int ends_in_failure(unsigned join_calls){return poll_state()&&view_state()==0x17&&fake_calls[3]==join_calls&&post_message(0x7000000000ull+0x716cb8,0x12f5)==0x156c&&(ST8((uint64_t)view_page+0x94,0),1);} // the add-on is not asked; the game's own not-found text
static int finish_join(void){return mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_OK,NULL)&&poll_state()&&view_state()==0;}
static void entry_cases(void){
 int saved=fake_ret[3];fake_ret[3]=2;mode_now=ONLINE_COOP;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);addon_test_override=&fake_addon;
 unsigned calls=fake_calls[3],before=spawns;
 // Open: the thread was started once, nothing asks the add-on, the view stays in 0x12 frame after frame.
 assert(open_entry()&&spawns==before+1&&entry_fn&&poll_state()&&poll_state()&&view_state()==0x12&&fake_calls[3]==calls);
 // The answer is read once the thread has finished; the typed text goes to join. The request asks for 1 to 64 characters, and input was blocked and given back.
 assert(player_answers(1,"ab-12")&&entry_max==ONLINE_ADDON_PASSCODE_MAX&&entry_min==1&&blocks_on==blocks_off);
 assert(entry_prompt[0]=='J'&&entry_prompt[5]==0xe9&&entry_prompt[6]==0x52a0&&entry_prompt[7]==0); // the menu text, as UTF-16 and ended
 assert(entry_game_presents==1); // the game keeps presenting beside this entry: the front end must not repeat frames of its own
 assert(poll_state()&&view_state()==0xf&&fake_calls[3]==calls+1&&!strcmp(fake_text,"ab-12")&&finish_join());
 // The longest passcode goes through; one character more is over the cap and ends as not found without asking the add-on.
 char longest[ONLINE_ADDON_PASSCODE_MAX+2];memset(longest,'7',sizeof longest);longest[ONLINE_ADDON_PASSCODE_MAX]=0;calls=fake_calls[3];
 assert(open_entry()&&player_answers(1,longest)&&poll_state()&&view_state()==0xf&&fake_calls[3]==calls+1&&!strcmp(fake_text,longest)&&finish_join());
 longest[ONLINE_ADDON_PASSCODE_MAX]='7';longest[ONLINE_ADDON_PASSCODE_MAX+1]=0;calls=fake_calls[3];
 assert(open_entry()&&player_answers(1,longest)&&poll_state()&&view_state()==0xf&&ends_in_failure(calls));
 // A character a passcode cannot have (a space, an underscore, a byte over 0x7f): the same road.
 const char *bad[]={"ab c","a_b","a\xc3\xa9"};
 for(unsigned i=0;i<3;++i){assert(open_entry()&&player_answers(1,bad[i])&&poll_state()&&view_state()==0xf&&ends_in_failure(calls));}
 // A pasted code with a trailing newline or spaces (or leading ones) joins as the code itself; only white space is nothing.
 assert(open_entry()&&player_answers(1,"ab-12\r\n  ")&&poll_state()&&view_state()==0xf&&fake_calls[3]==calls+1&&!strcmp(fake_text,"ab-12")&&finish_join());
 assert(open_entry()&&player_answers(1," \t4242\n")&&poll_state()&&view_state()==0xf&&!strcmp(fake_text,"4242")&&finish_join());
 assert(open_entry()&&player_answers(1,"ab 12\n")&&poll_state()&&view_state()==0xf&&ends_in_failure(calls+2)); // a space inside is still not a code
 assert(open_entry()&&player_answers(1," \n ")&&poll_state()&&view_state()==0&&fake_calls[3]==calls+2);
 calls=fake_calls[3];
 // Cancelled, and confirmed with nothing typed: the squad screen is as it was and the add-on is not asked.
 assert(open_entry()&&player_answers(0,"")&&poll_state()&&view_state()==0&&fake_calls[3]==calls);
 assert(open_entry()&&player_answers(1,"")&&poll_state()&&view_state()==0&&fake_calls[3]==calls);
 // A second Confirm while an entry is open is refused (the view goes back to idle, no second thread); the first entry's answer is dropped.
 before=spawns;assert(open_entry()&&spawns==before+1);ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;assert(poll_state()&&view_state()==0&&spawns==before+1);
 assert(player_answers(1,"first")&&!poll_state()&&view_state()==0&&fake_calls[3]==calls); // the view is idle: the hook has nothing to take
 // The screen closing while the entry is open: the view is gone, the answer arrives later and nothing reads it; the next entry starts clean.
 assert(open_entry());ST8((uint64_t)view_page+0x94,0);assert(player_answers(1,"gone")&&!poll_state()&&fake_calls[3]==calls);
 assert(open_entry()&&poll_state()&&view_state()==0x12&&fake_calls[3]==calls);
 assert(player_answers(1,"later")&&poll_state()&&view_state()==0xf&&!strcmp(fake_text,"later")&&finish_join());
 // The add-on refuses (what its action does after a mods restart): the same failure window as for any refused join.
 fake_ret[3]=0;calls=fake_calls[3];assert(open_entry()&&player_answers(1,"4242")&&poll_state()&&view_state()==0xf&&fake_calls[3]==calls+1);
 assert(poll_state()&&view_state()==0x17&&post_message(0x7000000000ull+0x716cb8,0x12f5)==0x156c);ST8((uint64_t)view_page+0x94,0);
 assert(blocks_on==blocks_off);
 fake_ret[3]=saved;set_routes(OWN_GAME,OWN_GAME,OWN_GAME,OWN_GAME);
}
// The Online rows of the main menu while the add-on's session is up (online_ext_on, the one flag): the answer table gives yes at the named callers of the
// session query (hook 7) and the ready query (hook 10), and the game's own answer at every other caller. Nothing changes unless the route is ours.
static const struct { unsigned hook; uint64_t site; } row_sites[]={{7,0x838360},{7,0x838440},{10,0x838448},{7,0x838558},{10,0x838560},{7,0x838640},{10,0x838648}};
static int rows_answer(int yes){uint64_t r=9;for(unsigned i=0;i<sizeof row_sites/sizeof *row_sites;++i){r=9;int a=hook(row_sites[i].hook,B+row_sites[i].site,0,0,&r);if(yes?!(a&&r==1):a)return 0;}return 1;}
static int others_decline(void){uint64_t r;return !hook(7,B+0x16190,0,0,&r)&&!hook(7,B+0x6affa8,0,0,&r)&&!hook(7,B+0x929144,0,0,&r)&&!hook(10,B+0x6ec624,0,0,&r)&&!hook(10,B+0x83873c,0,0,&r)&&!hook(10,B+0x929134,0,0,&r) // callers with no row
  &&!hook(7,B+0x838448,0,0,&r)&&!hook(10,B+0x838360,0,0,&r)&&!hook(7,B+0x715c88,0,0,&r) // a row's caller asked the other check
  &&!hook(1,B+0x6aff50,0,0,&r)&&!hook(1,B+0xc88d8,0,0,&r)&&!hook(1,B+0x78b5b8,0,0,&r);} // the game's online check: no blanket yes
static void session_rows_cases(void){
 const OnlineAddon *saved=addon_test_override;addon_test_override=&fake_addon;
 mode_now=ONLINE_COOP;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);
 ext_on_now=0;assert(rows_answer(0)&&others_decline()); // no session: the game's answer at every caller, rows or not
 ext_on_now=1;assert(rows_answer(1)&&others_decline()); // a session: yes at the rows' callers only
 mode_now=ONLINE_HYBRID;assert(rows_answer(1)&&others_decline()); // Hybrid with a session: the same
 ext_on_now=0;assert(rows_answer(0)); // Hybrid without one: the game's
 ext_on_now=1;mode_now=ONLINE_OFF;assert(rows_answer(0)&&others_decline()); // Off and Simulated: the game's answer whatever the flag says
 mode_now=ONLINE_SIMULATED;assert(rows_answer(0)&&others_decline());
 mode_now=ONLINE_COOP;set_routes(OWN_GAME,OWN_SIM,OWN_SIM,OWN_SIM);assert(rows_answer(0)); // no card is the add-on's
 set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);assert(rows_answer(1)); // the route is ours again
 ext_on_now=0;mode_now=ONLINE_COOP;set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);addon_test_override=saved;}
int main(void){
 uint64_t r;(void)animated_component;
 rt_native_ui_read64=fake_guest_word; // the dialog holder word lives at a guest address the fixture does not have
 rt_native_ui_next_region=fake_region;stock_table();
 mod_ui_reset("");mod_native_ui_reset();mod_native_ui_set_wake(wake);
 assert(rt_native_ui_capable());
 ModIntent intent;
 // The route is read by rt_native_ui_route_read (rt_boot, and on a change of mode): before that nothing is ours, whatever the table says.
 addon_test_override=&fake_addon;route_table[OPT_FRIENDS]=OWN_EXT;assert(nothing_answers());addon_test_override=NULL;route_table[OPT_FRIENDS]=OWN_GAME;
 // No add-on, in every Online mode: Off (the game owns every option), Simulated and Co-op or Hybrid without an add-on (they run as Simulated,
 // so simulated online owns connect and quick). Every squad screen hook declines and nothing reads the pad.
 mode_now=ONLINE_OFF;set_routes(OWN_GAME,OWN_GAME,OWN_GAME,OWN_GAME);route_table[OPT_CONNECT]=OWN_GAME;assert(nothing_answers());
 mode_now=ONLINE_SIMULATED;set_routes(OWN_SIM,OWN_GAME,OWN_GAME,OWN_GAME);route_table[OPT_CONNECT]=OWN_SIM;assert(nothing_answers());
 // Co-op with no add-on registered runs as Simulated: the same.
 mode_now=ONLINE_COOP;addon_test_override=NULL;route_table[OPT_CONNECT]=OWN_SIM;set_routes(OWN_SIM,OWN_GAME,OWN_GAME,OWN_GAME);assert(nothing_answers());
 // An add-on is registered but owns no card (Co-op where it serves other options only): the squad screen stays the game's, the connect entry opens.
 mode_now=ONLINE_COOP;addon_test_override=&fake_addon;route_table[OPT_CONNECT]=OWN_GAME;set_routes(OWN_GAME,OWN_GAME,OWN_GAME,OWN_GAME);assert(nothing_answers());
 assert(hook(0,B+0x8383e8,0x2280,0,&r)&&r==1);
 // The connect entry's story condition: Co-op and Hybrid only, only 0x2280 with x1 == 0, only from the connect entry's enabled check.
 for(mode_now=ONLINE_OFF;mode_now<=ONLINE_HYBRID;++mode_now){
  int yes=mode_now==ONLINE_COOP||mode_now==ONLINE_HYBRID;r=7;
  assert(hook(0,B+0x8383e8,0x2280,0,&r)==yes&&r==(yes?1u:0x2280u));
  assert(!hook(0,B+0x8383ec,0x2280,0,&r)&&!hook(0,B+0x8383e8,0x2281,0,&r)&&!hook(0,B+0x8383e8,0x2280,1,&r));}
 mode_now=ONLINE_COOP;entry_cases();
 // A native add-on, no Lua registration at all (the registry is not even supported here): the cards answer through addon_steps.c's
 // online_addon(), and a pending create or join gets its answer through mod_native_ui_addon_report. Create and join are pending (2).
 {
  fake_ret[1]=fake_ret[2]=fake_ret[3]=2;
  mode_now=ONLINE_COOP;route_table[OPT_CONNECT]=OWN_GAME;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);
  struct {unsigned id;uint64_t site;} native_sites[]={{1,0x78b8e4},{2,0x78bab4},{3,0x71632c}};
  for(unsigned i=0;i<3;++i){r=7;assert(hook(native_sites[i].id,B+native_sites[i].site,0,0,&r)&&r==1);assert(!hook(native_sites[i].id,B+native_sites[i].site+4,0,0,&r));}
  assert(!online_input(0,B+0x7174a4,&r)&&!online_input(1,B+0x7174a4,&r)&&online_input(2,B+0x7174a4,&r)&&online_input(3,B+0x7174a4,&r));
  // Connect: the yes is skipped while simulated online owns it (Hybrid), the add-on's or the game's connect option gets it.
  route_table[OPT_CONNECT]=OWN_SIM;assert(!hook(1,B+0x78b8e4,0,0,&r)&&hook(2,B+0x78bab4,0,0,&r)&&online_input(2,B+0x7174a4,&r));
  route_table[OPT_CONNECT]=OWN_EXT;assert(hook(1,B+0x78b8e4,0,0,&r)&&r==1);route_table[OPT_CONNECT]=OWN_GAME;assert(hook(1,B+0x78b8e4,0,0,&r)&&r==1);
  // Friends: the handler runs from the input hook and the press shows. Create: the game's dialog, then the handler (pending), then the answer.
  unsigned friends=fake_calls[1],anim=animations;assert(press(1)&&fake_calls[1]==friends+1&&animations==anim+1);
  unsigned creates=fake_calls[2];
  assert(confirm_option_fake(0xb)&&fake_calls[2]==creates+1&&mod_native_ui_result()==MOD_NATIVE_PENDING&&state_hook(B+0x71631c)&&view_state()==0xc);
  assert(!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0xc); // no Lua owner: the Lua report refuses, the wait goes on
  assert(!mod_native_ui_addon_report(OPEN_WAIT,7,NULL)&&!mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_OK,"text")&&!mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_FAILED,"")&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0); // host.h's report: a native add-on needs no mod_native_ui.h calls
  // Join: a handler answering 1 is answered by the hook itself; a pending one waits for the report, and a failure shows the game's own window.
  unsigned joins=fake_calls[3];fake_ret[3]=1;assert(confirm_option_fake(0xe)&&fake_calls[3]==joins+1&&mod_native_ui_result()==MOD_NATIVE_OK&&state_hook(B+0x71631c)&&view_state()==0);
  fake_ret[3]=2;assert(confirm_option_fake(0xe)&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c);ST8((uint64_t)view_page+0x94,0);
  assert(confirm_option_fake(0xb)&&online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5);ST8((uint64_t)view_page+0x94,0);
  // A native add-on's toast: no Lua owner, the game's own toast with the add-on's words.
  unsigned posts=toast_posts;assert(online_addon_toast("From a native add-on.")&&!online_addon_toast("")&&!online_addon_toast("two\nlines"));
  assert(!state_hook(B+0x71631c)&&toast_posts==posts+1&&row_says(MESSAGE_TOAST_ROW,"From a native add-on."));
  fake_now+=TOAST_NS;assert(!state_hook(B+0x71631c)&&row_says(MESSAGE_TOAST_ROW,NULL));
  // A report is accepted only while a wait is open: none is open now (the waits above are settled), so every answer is refused.
  assert(!online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)&&!online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,"Too late.")&&!mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_OK,NULL));
  // Each wait takes one answer: the first stands, a second (either kind) is refused and changes nothing.
  fake_ret[3]=2;assert(confirm_option_fake(0xe)&&online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,NULL)&&!online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)&&!online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,"Second.")&&mod_native_ui_result()==MOD_NATIVE_FAILED);
  assert(state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c);ST8((uint64_t)view_page+0x94,0);
  assert(!online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)); // the settled wait is closed
  // The wait for a pending answer ends after 20 seconds of real time, whatever the frame rate. The timeout tells the add-on once (leave),
  // closes the wait (a late answer is refused) and a retry opens a new one.
  unsigned leaves=fake_leaves;fake_ret[2]=2;assert(confirm_option_fake(0xb));
  for(unsigned i=0;i<100000&&view_state()==0xc;++i)assert(state_hook(B+0x71631c)); // many frames, no time passing: still waiting
  assert(view_state()==0xc&&fake_leaves==leaves);fake_now+=20000000000ull-1;assert(state_hook(B+0x71631c)&&view_state()==0xc&&fake_leaves==leaves);
  fake_now+=1;assert(state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5&&fake_leaves==leaves+1);
  assert(!state_hook(B+0x71631c)&&view_state()==0x17&&fake_leaves==leaves+1); // the failure window is up: leave is not called again
  ST8((uint64_t)view_page+0x94,0);
  // The number create read in the attempt that timed out: no wait is open now, so it is refused, as is wait 0.
  unsigned old_wait=fake_wait;
  assert(old_wait&&!online_addon_wait()&&!online_addon_report(old_wait,ONLINE_ADDON_OK,NULL)&&!online_addon_report(0,ONLINE_ADDON_OK,NULL)&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  // The retry has a new number (the one its create read). The old number, 0 and a number that was never given are refused; the right one is accepted.
  assert(confirm_option_fake(0xb)&&fake_wait&&fake_wait!=old_wait&&online_addon_wait()==fake_wait&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(!online_addon_report(old_wait,ONLINE_ADDON_OK,NULL)&&!online_addon_report(old_wait,ONLINE_ADDON_FAILED,"Late.")&&!online_addon_report(0,ONLINE_ADDON_OK,NULL)&&!online_addon_report(0,ONLINE_ADDON_FAILED,NULL)&&!online_addon_report(fake_wait+1,ONLINE_ADDON_OK,NULL));
  assert(mod_native_ui_result()==MOD_NATIVE_PENDING&&state_hook(B+0x71631c)&&view_state()==0xc);
  assert(online_addon_report(fake_wait,ONLINE_ADDON_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0);
  assert(fake_leaves==leaves+1); // a settled retry does not call leave
  // A handler that refuses (0) is a failure the add-on knows about: no leave.
  fake_ret[2]=0;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&view_state()==0x17&&fake_leaves==leaves+1);ST8((uint64_t)view_page+0x94,0);fake_ret[2]=2;
  // A handler that reports itself and then returns 1: OK stands (the card's own report is refused, the wait already has its answer), so there
  // is no failure window. A FAILED report followed by a 1 still shows the failure.
  fake_ret[2]=fake_ret[3]=1;fake_self=ONLINE_ADDON_OK;
  assert(confirm_option_fake(0xb)&&mod_native_ui_result()==MOD_NATIVE_OK&&state_hook(B+0x71631c)&&view_state()==0&&fake_leaves==leaves+1);
  assert(confirm_option_fake(0xe)&&mod_native_ui_result()==MOD_NATIVE_OK&&state_hook(B+0x71631c)&&view_state()==0);
  fake_self=ONLINE_ADDON_FAILED;
  assert(confirm_option_fake(0xb)&&mod_native_ui_result()==MOD_NATIVE_FAILED&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5);ST8((uint64_t)view_page+0x94,0);
  assert(confirm_option_fake(0xe)&&mod_native_ui_result()==MOD_NATIVE_FAILED&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c);ST8((uint64_t)view_page+0x94,0);
  fake_self=-1;fake_ret[2]=2;
  // The game's busy window: on from the Confirm while the answer is pending, off when the wait ends by any road. The fixture counts each open
  // and close and checks in rt_call, on every call, that they alternate and that the accessor is handed the holder the adapter read.
  {
   unsigned on=busy_ons,off=busy_offs;fake_ret[2]=fake_ret[3]=2;
   // Pending create: open at once, once; still open on later frames; the report alone does not close it, the state hook that reads it does, first.
   assert(confirm_option_fake(0xb)&&busy_ons==on+1&&busy_offs==off);
   for(unsigned i=0;i<3;++i)assert(state_hook(B+0x71631c)&&view_state()==0xc&&busy_ons==on+1&&busy_offs==off);
   assert(online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)&&busy_offs==off);
   assert(state_hook(B+0x71631c)&&view_state()==0&&busy_ons==on+1&&busy_offs==off+1);
   // Join, answered with a failure: closed before the game's failure window is raised.
   assert(confirm_option_fake(0xe)&&busy_ons==on+2&&busy_offs==off+1);
   assert(online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17&&busy_offs==off+2);ST8((uint64_t)view_page+0x94,0);
   // No answer: open for the full 20 seconds, closed at the timeout.
   assert(confirm_option_fake(0xb)&&busy_ons==on+3);
   fake_now+=20000000000ull-1;assert(state_hook(B+0x71631c)&&view_state()==0xc&&busy_offs==off+2);
   fake_now+=1;assert(state_hook(B+0x71631c)&&view_state()==0x17&&busy_offs==off+3);ST8((uint64_t)view_page+0x94,0);
   // Answers known at once open nothing: a refusing handler, a handler that is done, one whose own report was refused (it failed first).
   fake_ret[2]=0;assert(confirm_option_fake(0xb)&&busy_ons==on+3&&state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);
   fake_ret[3]=1;assert(confirm_option_fake(0xe)&&state_hook(B+0x71631c)&&view_state()==0);
   fake_self=ONLINE_ADDON_FAILED;fake_ret[2]=1;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);fake_self=-1;
   assert(busy_ons==on+3&&busy_offs==off+3);
   // The screen is left during the wait: the idle hook (the view is idle again) and the state hook in another state both close it, and the
   // wait is forgotten. Another caller of the same functions closes nothing, and a state hook in the wait's own state does not.
   fake_ret[2]=2;assert(confirm_option_fake(0xb)&&busy_ons==on+4);
   assert(!hook(3,B+0x999,0,0,&r)&&!state_hook(B+0x999)&&busy_offs==off+3&&state_hook(B+0x71631c)&&busy_offs==off+3);
   ST8((uint64_t)view_page+0x94,0);assert(hook(3,B+0x71632c,0,0,&r)&&r==1&&busy_offs==off+4);
   ST8((uint64_t)view_page+0x94,0xc);assert(!state_hook(B+0x71631c)); // the forgotten wait: the original state runs
   ST8((uint64_t)view_page+0x94,0);
   assert(confirm_option_fake(0xb)&&busy_ons==on+5);ST8((uint64_t)view_page+0x94,0x11);assert(!state_hook(B+0x71631c)&&busy_offs==off+5&&view_state()==0x11);
   ST8((uint64_t)view_page+0x94,0);assert(hook(3,B+0x71632c,0,0,&r)&&busy_ons==on+5&&busy_offs==off+5); // idle with nothing open: nothing to close
   // A late report of a wait that timed out neither opens nor closes anything; the retry's own number settles the retry.
   assert(confirm_option_fake(0xb)&&busy_ons==on+6);unsigned old=OPEN_WAIT;
   fake_now+=20000000000ull;assert(state_hook(B+0x71631c)&&view_state()==0x17&&busy_offs==off+6);ST8((uint64_t)view_page+0x94,0);
   assert(confirm_option_fake(0xb)&&busy_ons==on+7&&OPEN_WAIT!=old);
   assert(!online_addon_report(old,ONLINE_ADDON_OK,NULL)&&!online_addon_report(old,ONLINE_ADDON_FAILED,"Late.")&&state_hook(B+0x71631c)&&view_state()==0xc&&busy_ons==on+7&&busy_offs==off+6);
   unsigned open=OPEN_WAIT;assert(online_addon_report(open,ONLINE_ADDON_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0&&busy_offs==off+7);
   assert(!online_addon_report(open,ONLINE_ADDON_FAILED,NULL)&&!online_addon_report(old,ONLINE_ADDON_OK,NULL)&&!state_hook(B+0x71631c)&&busy_ons==on+7&&busy_offs==off+7);
   fake_ret[2]=fake_ret[3]=2;
   // Leaving the screen ends the wait, not only forgets it: no later report settles it, and the add-on is told once (leave), as at the timeout.
   // By the state hook (the view is in another state):
   {unsigned lv=fake_leaves;assert(confirm_option_fake(0xb)&&busy_ons==on+8);unsigned w=OPEN_WAIT;assert(w);
    ST8((uint64_t)view_page+0x94,0x11);assert(!state_hook(B+0x71631c)&&busy_offs==off+8&&fake_leaves==lv+1);
    assert(!online_addon_report(w,ONLINE_ADDON_OK,NULL)&&!online_addon_report(w,ONLINE_ADDON_FAILED,NULL)&&!OPEN_WAIT&&mod_native_ui_result()==MOD_NATIVE_PENDING);
    assert(!state_hook(B+0x71631c)&&hook(3,B+0x71632c,0,0,&r)&&fake_leaves==lv+1&&busy_offs==off+8);ST8((uint64_t)view_page+0x94,0);} // the second look finds nothing: leave is not repeated
   // By the idle hook:
   {unsigned lv=fake_leaves;assert(confirm_option_fake(0xb)&&busy_ons==on+9);unsigned w=OPEN_WAIT;
    ST8((uint64_t)view_page+0x94,0);assert(hook(3,B+0x71632c,0,0,&r)&&busy_offs==off+9&&fake_leaves==lv+1);
    assert(!online_addon_report(w,ONLINE_ADDON_OK,NULL)&&!OPEN_WAIT);}
   // With no dialog holder there is no window, and the wait is still ended and the add-on told (the end is keyed on the wait, not the window).
   {unsigned lv=fake_leaves;no_holder=1;assert(confirm_option_fake(0xe)&&busy_ons==on+9);unsigned w=OPEN_WAIT;assert(w);
    ST8((uint64_t)view_page+0x94,0);assert(hook(3,B+0x71632c,0,0,&r)&&busy_ons==on+9&&busy_offs==off+9&&fake_leaves==lv+1);
    assert(!online_addon_report(w,ONLINE_ADDON_OK,NULL)&&!OPEN_WAIT);
    assert(confirm_option_fake(0xb)&&!online_addon_report(w,ONLINE_ADDON_OK,NULL));unsigned w2=OPEN_WAIT;assert(w2&&w2!=w); // the next wait is not touched by the old number
    ST8((uint64_t)view_page+0x94,0x11);assert(!state_hook(B+0x71631c)&&fake_leaves==lv+2);no_holder=0;ST8((uint64_t)view_page+0x94,0);}
   // A wait that was answered before the screen was left, or refused at once, needs no leave: the add-on knows its own answer.
   {unsigned lv=fake_leaves;assert(confirm_option_fake(0xb));assert(online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL));
    ST8((uint64_t)view_page+0x94,0);assert(hook(3,B+0x71632c,0,0,&r)&&fake_leaves==lv&&busy_offs==off+10);
    fake_ret[2]=0;assert(confirm_option_fake(0xb)&&hook(3,B+0x71632c,0,0,&r)&&fake_leaves==lv);ST8((uint64_t)view_page+0x94,0);fake_ret[2]=2;}
   fake_ret[2]=fake_ret[3]=2;
  }
  fake_ret[1]=fake_ret[2]=fake_ret[3]=-1;
 }
 // From here the fixture stands in for host.online.register_addon: the add-on's handlers hand the cards to a Lua mod's actions.
 // Every card is the add-on's until the routing cases below.
 answer_consumed=toast_posts=0;mode_now=ONLINE_COOP;set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);
 ModNativeUi request={0};strcpy(request.owner,"alpha");request.features=MOD_NATIVE_ADDON|MOD_NATIVE_DETAILS;strcpy(request.action[MOD_NATIVE_DETAILS_START],"start");
 strcpy(request.action[MOD_NATIVE_CREATE_PRIVATE],"host");strcpy(request.action[MOD_NATIVE_PLAY_PRIVATE],"join");strcpy(request.action[MOD_NATIVE_LEAVE],"leave");
 assert(!strcmp(mod_native_ui_register_addon(&request),"unsupported")); // support never switched on
 mod_native_ui_support(1);
 addon_test_override=NULL; // the registry hands its OnlineAddon to the recording stand-in of online_addon_register
 assert(!mod_native_ui_register_addon(&request)&&!strcmp(mod_native_ui_register_addon(&request),"full"));
 assert(addon_test_seen()&&addon_test_seen()->flags==ONLINE_ADDON_DETAILS&&addon_test_seen()->start&&addon_test_seen()->leave);
 addon_test_forget();addon_test_override=&fake_addon;
 // The three connection checks answer yes only from their own call sites.
 struct {unsigned id;uint64_t site;} sites[]={{1,0x78b8e4},{2,0x78bab4},{3,0x71632c}};
 for(unsigned i=0;i<3;++i){r=7;assert(hook(sites[i].id,B+sites[i].site,0,0,&r)&&r==1);assert(!hook(sites[i].id,B+sites[i].site+4,0,0,&r)&&!hook(sites[i].id,B,0,0,&r));}
 assert(!hook(9,B+0x78b8e4,0,0,&r)); // unknown hook id
 // Input: not the registered caller, no Confirm, and a bad view are all left to the original handler.
 publish(MOD_LOADED);
 assert(!input(2,4,B+0x716330));
 assert(!input(2,0,B+0x716338)&&!input(2,0x2000,B+0x716338));
 { Cpu c={0};c.x[0]=0;c.x[30]=B+0x716338;pad=4;assert(!rt_native_ui_hook(4,&c)); }

 // Create and join card with an action: the original handler runs (it raises the game's dialog); the online query is
 // answered yes for exactly those two options, and only from the input handler's call site.
 animations=0;assert(!input(2,4,B+0x716338)&&!input(3,4,B+0x716338)&&!animations&&!mod_ui_intent_pop(&intent)&&!wakes);
 for(unsigned o=0;o<8;++o){r=7;int yes=online_input(o,B+0x7174a4,&r);assert(yes==(o==2||o==3));if(yes)assert(r==1);}
 assert(!online_input(2,B+0x7174a8,&r)&&!online_input(2,B+0x7174a0,&r));
 { Cpu c={0};c.x[19]=0;c.x[30]=B+0x7174a4;assert(!rt_native_ui_hook(1,&c)); } // bad view
 // The state handler: only from its call site, and only in the states it owns.
 ST8((uint64_t)view_page+0x94,0);assert(!state_hook(B+0x71631c)&&!state_hook(B+0x716320));
 ST8((uint64_t)view_page+0x94,0xb);assert(!state_hook(B+0x716320));
 dialog_answer=0;assert(state_hook(B+0x71631c)&&view_state()==0xb&&!answer_consumed&&!mod_ui_intent_pop(&intent)); // dialog still open
 dialog_answer=-1;assert(state_hook(B+0x71631c)&&view_state()==0&&answer_consumed==1&&!mod_ui_intent_pop(&intent)); // Cancel
 ST8((uint64_t)view_page+0x94,0xb);dialog_answer=2;assert(state_hook(B+0x71631c)&&view_state()==0&&answer_consumed==2); // Back
 ST8((uint64_t)view_page+0x94,0xb);dialog_answer=1; // Confirm: the mod action runs and the view waits
 assert(state_hook(B+0x71631c)&&view_state()==0xc&&answer_consumed==3&&mod_ui_intent_pop(&intent)&&intent.native&&!strcmp(intent.action,"host"));
 assert(mod_ui_intent_current(&intent));
 // Confirming found the spare message rows in the (fake) heap without changing them; the string after them is intact.
 for(unsigned k=0;k<MESSAGE_ROWS;++k)assert(row_says(k,NULL));
 assert(!strcmp((char *)(uintptr_t)row_pos[MESSAGE_LABEL_ROW]+message_text_row(MESSAGE_LABEL_ROW)->lang[0].length+1,"neighbour"));
 assert(region_calls>0&&rows_logs==1&&strstr(rows_log,"label row 0 (not searched")); // an add-on without details: the timer label row is not searched for
 assert(region_calls>0);unsigned searched=region_calls;confirms=1; // the next Confirm finds live copies and does not search again
 assert(state_hook(B+0x71631c)&&view_state()==0xc); // no report yet: keeps waiting
 assert(mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,NULL)&&!mod_native_ui_report_message("beta",OPEN_WAIT,MOD_NATIVE_OK,NULL)&&!mod_native_ui_report_message("alpha",OPEN_WAIT,7,NULL));
 assert(state_hook(B+0x71631c)&&view_state()==0); // success: back to idle
 // The game's online check keeps its dialog-option rule for the squad screen option handler's own call: the first card is not sent into the missing online client.
 assert(!online_input(0,B+0x7174a4,&r)&&!online_input(1,B+0x7174a4,&r)&&online_input(2,B+0x7174a4,&r)&&r==1);
 assert(!hook(1,B+0x6afef4+4,0,0,&r)); // only the connect state machine's own call site is answered
 // A failure without text shows the game's own window: Host create-failed (0x12f5, unchanged), Join 0x156c.
 assert(confirm_option(0xb)&&mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17);
 assert(post_message(B+0x716cb8,0x12f5)==0x12f5);
 assert(confirm_option(0xe)&&mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17);
 assert(post_message(B+0x716cbc,0x12f5)==0x12f5&&post_message(B+0x716cb8,0x12f5)==0x156c&&post_message(B+0x716cb8,0x12f5)==0x12f5); // once, only at the guarded post
 // A failure with the mod's own text shows it in a spare row, in the same window.
 assert(fail_with(0xe,"First test text.")==message_text_row(0)->id&&row_says(0,"First test text."));
 assert(fail_with(0xb,"First test text.")==message_text_row(0)->id); // the same text reuses its row, for either option
 assert(fail_with(0xb,"Second test text.")==message_text_row(1)->id&&row_says(1,"Second test text."));
 assert(fail_with(0xe,"Third test text.")==message_text_row(2)->id&&row_says(2,"Third test text."));
 assert(fail_with(0xb,"Line one\nLine two")==message_text_row(0)->id&&row_says(0,"Line one\nLine two")); // the fourth takes the least recently used row
 assert(fail_with(0xb,"First test text.")==message_text_row(1)->id&&row_says(1,"First test text.")&&row_says(2,"Third test text."));
 assert(!strcmp((char *)(uintptr_t)row_pos[MESSAGE_LABEL_ROW]+message_text_row(MESSAGE_LABEL_ROW)->lang[0].length+1,"neighbour"));
 assert(region_calls==searched); // every Confirm so far found live copies: no further search
 // The failure text from native code reaches the window the same way: through mod_native_ui_addon_report, with no Lua owner involved.
 assert(confirm_option(0xb)&&online_addon_report(OPEN_WAIT,ONLINE_ADDON_FAILED,"Native text.")&&state_hook(B+0x71631c)&&view_state()==0x17);
 assert(post_message(B+0x716cb8,0x12f5)==message_text_row(2)->id&&row_says(2,"Native text."));ST8((uint64_t)view_page+0x94,0);
 // The registry refuses a text that is empty, too long, not printable, with ok, or from another mod; a refused report changes nothing.
 {char longer[MESSAGE_TEXT_MAX+2];memset(longer,'a',sizeof longer);longer[sizeof longer-1]=0;char exact[MESSAGE_TEXT_MAX+1];memset(exact,'b',sizeof exact);exact[sizeof exact-1]=0;
  assert(confirm_option(0xb));
  assert(!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,"")&&!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,longer)&&!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,"bad\x01text")&&!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,"caf\xc3\xa9"));
  assert(!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,"text")&&!mod_native_ui_report_message("beta",0,MOD_NATIVE_FAILED,"text")&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,exact)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)<=message_text_row(2)->id); // the longest text fits
  assert(row_says(0,exact)||row_says(1,exact)||row_says(2,exact));}
 // The toast: the owner asks, the state hook (any state) takes the text once, writes it into the toast row, requests the game's
 // toast with id 0x241 on the message manager, and puts the row back later. One toast at a time; the latest text waits.
 {char t47[MESSAGE_TOAST_MAX+2];memset(t47,'x',sizeof t47);t47[sizeof t47-1]=0;char t46[MESSAGE_TOAST_MAX+1];memset(t46,'y',sizeof t46);t46[sizeof t46-1]=0;
  ST8((uint64_t)view_page+0x94,0);
  assert(!mod_native_ui_toast("beta","Hosting...")&&!mod_native_ui_toast("alpha","")&&!mod_native_ui_toast("alpha","two\nlines")&&!mod_native_ui_toast("alpha","caf\xc3\xa9")&&!mod_native_ui_toast("alpha",t47));
  assert(!state_hook(B+0x71631c)&&!toast_posts&&row_says(MESSAGE_TOAST_ROW,NULL)); // nothing asked: nothing happens
  assert(mod_native_ui_toast("alpha","Starting a squad..."));
  assert(!state_hook(B+0x71631c)&&toast_posts==1&&toast_manager==0x9999&&toast_id==0x241&&row_says(MESSAGE_TOAST_ROW,"Starting a squad..."));
  assert(!strcmp((char *)(uintptr_t)row_pos[MESSAGE_LABEL_ROW]+message_text_row(MESSAGE_LABEL_ROW)->lang[0].length+1,"neighbour")); // the neighbour is intact
  assert(mod_native_ui_toast("alpha","Second")&&mod_native_ui_toast("alpha","Third")); // waits for the one on screen; the latest wins
  fake_now+=TOAST_NS-1;assert(!state_hook(B+0x71631c)&&toast_posts==1&&row_says(MESSAGE_TOAST_ROW,"Starting a squad...")); // just short of the hold: still there
  fake_now+=1;assert(!state_hook(B+0x71631c)&&toast_posts==2&&row_says(MESSAGE_TOAST_ROW,"Third")); // put back, and the waiting text takes over
  // Idle (state 0) never reaches the state hook in the game (owner run 5): the idle hook expires and shows toasts on its own.
  {uint64_t r=0;fake_now+=TOAST_NS-1;assert(hook(3,B+0x71632c,0,0,&r)&&r==1&&toast_posts==2&&row_says(MESSAGE_TOAST_ROW,"Third"));
   fake_now+=1;assert(hook(3,B+0x71632c,0,0,&r)&&r==1&&toast_posts==2&&row_says(MESSAGE_TOAST_ROW,NULL)); // restored from idle alone
   assert(mod_native_ui_toast("alpha","From idle")&&hook(3,B+0x71632c,0,0,&r)&&r==1&&toast_posts==3&&row_says(MESSAGE_TOAST_ROW,"From idle"));}
  // The restore runs from the squad screen's own call sites only, in any state: another caller of the same functions never writes the borrowed row.
  fake_now+=TOAST_NS;assert(!state_hook(B+0x999)&&!hook(3,B+0x999,0,0,&r)&&row_says(MESSAGE_TOAST_ROW,"From idle")&&toast_posts==3);
  assert(!state_hook(B+0x71631c)&&row_says(MESSAGE_TOAST_ROW,NULL)&&toast_posts==3);
  ST8((uint64_t)view_page+0x94,0xc);assert(!state_hook(B+0x71631c)); // a state the toast does not care about is untouched
  ST8((uint64_t)view_page+0x94,0);
  assert(mod_native_ui_toast("alpha",t46)&&!state_hook(B+0x71631c)&&toast_posts==4&&row_says(MESSAGE_TOAST_ROW,t46)); // the longest text fits the row
  fake_now+=TOAST_NS;assert(!state_hook(B+0x71631c));
  assert(row_says(MESSAGE_TOAST_ROW,NULL));
  for(unsigned k=0;k<MESSAGE_POOL_ROWS;++k)assert(row_says(k,NULL)||k<MESSAGE_POOL_ROWS); // the pool rows are untouched by toasts
 }
 // The details screen: opened after an add-on with ONLINE_ADDON_DETAILS answered OK, with what it reported (or create's buffer and join's text).
 {
  unsigned wakes_before=wakes;static OnlineAddon dets;static _Alignas(4096) uint8_t close_page[4096];
  dets=fake_addon;dets.flags=ONLINE_ADDON_DETAILS;dets.start=fake_start;
  addon_test_override=&dets;mode_now=ONLINE_COOP;set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);hook(2,B+0x78bab4,0,0,&r);
  ST64((uint64_t)view_page+0x88,(uint64_t)view_page+0x300);ST8((uint64_t)view_page+0x94,0);publish(MOD_LOADED);fake_ret[2]=fake_ret[3]=2;
  OnlineAddonDetails d={.mode=ONLINE_ADDON_MODE_DEFAULT};
  // No screen is open yet: the status text is refused, before the wait and during it.
  assert(!online_addon_details_status("1 / 4")&&!mod_native_ui_details_status("alpha","1 / 4"));
  // Without details nothing of the details screen runs on a squad screen build: no status call, no label row. With it, the build clears the status.
  { static OnlineAddon plain;plain=fake_addon;addon_test_override=&plain;unsigned reads=status_reads,clears=status_clears;
    assert(hook(2,B+0x78bab4,0,0,&r)&&r==1&&status_reads==reads&&status_clears==clears);
    addon_test_override=&dets;assert(hook(2,B+0x78bab4,0,0,&r)&&r==1&&status_clears==clears+1); }
  // The details hooks answer only while the screen is open, only at their own call site.
  assert(!hook(7,B+0x715c84,0,0,&r)&&!hook(8,B+0x715ca4,0,0,&r)&&!hook(9,B+0x715d78,0,0,&r));
  // A create that reports its passcode with the numbered wait: the busy window is up while it waits, then the screen opens with the code.
  { unsigned on=busy_ons,off=busy_offs,opens=details_opens;
    assert(confirm_option_fake(0xb)&&busy_ons==on+1&&busy_offs==off&&mod_native_ui_result()==MOD_NATIVE_PENDING);
    assert(!online_addon_details_status("1 / 4")); // during the wait: no screen yet, and the report would wipe it
    d.passcode="ABC123";assert(!online_addon_report_details(0,&d)&&!online_addon_report_details(OPEN_WAIT+1,&d)&&online_addon_report_details(OPEN_WAIT,&d));
    assert(!online_addon_report_details(OPEN_WAIT,&d)&&!online_addon_report(OPEN_WAIT,ONLINE_ADDON_OK,NULL)); // details, then OK: one answer per wait
    assert(state_hook(B+0x71631c)&&view_state()==0&&busy_offs==off+1&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_CREATED&&!strcmp(open_text,"ABC123")&&!clip_calls); }
  // Open: the three hooks answer from their call site. The status text goes to the pane (when the add-on has one); the close hook runs the add-on's handlers.
  assert(hook(7,B+0x715c84,0,0,&r)&&r==1&&!hook(7,B+0x715c88,0,0,&r)&&!hook(8,B+0x715ca8,0,0,&r)&&!hook(9,B+0x715d7c,0,0,&r));
  { unsigned calls=status_calls;assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&status_calls==calls);
    assert(start_calls==1&&start_row==0x1325); // opened in the field: the first timer call puts Return to Game on Start
    assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&start_calls==1); // once per open
    assert(online_addon_details_status("2 / 4")&&hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&status_calls==calls+1&&!strcmp(status_text,"2 / 4"));
    assert(!online_addon_details_status("")&&!online_addon_details_status("123456789")&&mod_native_ui_details_status("alpha","3 / 4")&&!mod_native_ui_details_status("beta","1 / 4")); }
  assert(input(2,4,B+0x716338)&&input(2,0,B+0x716338)); // the squad screen takes no input while the details screen is on top (swallowed)
  { Cpu c={0};ST32((uint64_t)close_page+0x70,1);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;unsigned leaves=fake_leaves;
    assert(!rt_native_ui_hook(9,&c)&&fake_leaves==leaves+1&&LD8((uint64_t)view_page+0xb2)==1&&view_state()==0); // Leave: the add-on's leave, the squad screen returns
    assert(!online_addon_details_status("2 / 4")&&!mod_native_ui_details_status("alpha","2 / 4")); // the screen closed: refused again
    assert(hook(7,B+0x715c84,0,0,&r)&&r==1); // fading out: still answered
    assert(!rt_native_ui_hook(9,&c)&&fake_leaves==leaves+1); } // closed: the close hook does nothing more
  assert(!input(2,4,B+0x716338)&&!input(2,0,B+0x716338)&&!hook(7,B+0x715c84,0,0,&r)); // the squad screen runs again: the hooks stand down
  // The add-on's session ends while the screen is up (the room closed, a kick, a lost link): the query answers no, so the game shows its own window
  // and then closes the screen itself, from its other call of the close. (0) the session ends before the screen's first query; (1) it begins after the
  // screen opened; (2) another session is up in its place.
  { unsigned leaves=fake_leaves,starts=fake_starts,gen=ext_gen_now;const OnlineAddonDetails up={.mode=ONLINE_ADDON_MODE_DEFAULT}; // no code: the cases below keep theirs
    for(int v=0;v<3;++v){
     assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&up));if(v!=1)session_begins();
     assert(state_hook(B+0x71631c)&&view_state()==0);
     if(v==1){assert(hook(7,B+0x715c84,0,0,&r)&&r==1);session_begins();}
     if(v!=0)assert(hook(7,B+0x715c84,0,0,&r)&&r==1);
     if(v==2)ext_gen_now++;else ext_on_now=0;
     assert(hook(7,B+0x715c84,0,0,&r)&&r==0);assert(hook(7,B+0x715c84,0,0,&r)&&r==0);
     ST8((uint64_t)view_page+0xb2,0);Cpu c={0};c.x[30]=B+0x715c78;unsigned clears=status_clears;
     assert(!rt_native_ui_hook(9,&c));assert(LD8((uint64_t)view_page+0xb2)==1&&view_state()==0&&status_clears==clears+1); // the squad screen returns
     assert(fake_leaves==leaves&&fake_starts==starts&&!online_addon_details_status("2 / 4")); // no button was pressed: the add-on is not asked
     assert(hook(7,B+0x715c84,0,0,&r)&&r==1);assert(!rt_native_ui_hook(9,&c)&&status_clears==clears+1); // fading out: yes again, and closed once
     assert(!input(2,0,B+0x716338)&&!hook(7,B+0x715c84,0,0,&r));ext_on_now=0; }
    // Leave with the session up: the add-on's leave ends it while the screen fades out, which keeps the yes (no window after the player's own Leave).
    assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&up));session_begins();assert(state_hook(B+0x71631c)&&view_state()==0);
    Cpu c={0};ST32((uint64_t)close_page+0x70,1);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;
    assert(!rt_native_ui_hook(9,&c)&&fake_leaves==leaves+1);ext_on_now=0;assert(hook(7,B+0x715c84,0,0,&r)&&r==1);
    assert(!input(2,0,B+0x716338)&&!hook(7,B+0x715c84,0,0,&r));ext_gen_now=gen; }
  // Join reported with the typed text, then Start.
  { unsigned opens=details_opens;fake_ret[3]=1;assert(confirm_option_fake(0xe)&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_JOINED&&!strcmp(open_text,"4242"));fake_ret[3]=2;
    Cpu c={0};ST32((uint64_t)close_page+0x70,0);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;unsigned starts=fake_starts;
    assert(!rt_native_ui_hook(9,&c)&&fake_starts==starts+1&&view_state()==0x11); // Start: the add-on's start, the squad screen leaves
    assert(hook(7,B+0x715c84,0,0,&r)&&r==1); // fading out after Start: still answered while the view runs state 0x11
    ST8((uint64_t)view_page+0x94,1);state_hook(B+0x71631c);assert(!hook(7,B+0x715c84,0,0,&r)&&!hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)); // the view's exit flag: the hooks stand down
    hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); }
  // The add-on's session is up (online_ext_on): in Co-op or Hybrid the join card asks for no passcode, the add-on is asked with no text and the details screen
  // shows the session the player is in (the last passcode, in-squad mode). Nothing else asks: with no session, or in another Online mode, the entry opens.
  { unsigned opens=details_opens,before=spawns,calls=fake_calls[3];fake_ret[3]=1;
    for(int m=ONLINE_COOP;m<=ONLINE_HYBRID;++m){mode_now=m;if(m==ONLINE_COOP)session_begins();ext_on_now=1;calls=fake_calls[3];before=spawns;opens=details_opens;
     ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;
     assert(state_hook(B+0x71631c));assert(view_state()==0xf);assert(spawns==before&&fake_calls[3]==calls+1&&!fake_text[0]);assert(state_hook(B+0x71631c)&&view_state()==0);assert(details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_IN_SQUAD&&!strcmp(open_text,"4242"));
     hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);}
    ext_on_now=0;mode_now=ONLINE_COOP;calls=fake_calls[3];before=spawns;assert(open_entry()&&spawns==before+1&&fake_calls[3]==calls&&player_answers(0,"")&&poll_state()&&view_state()==0); // no session: the entry
    ext_on_now=1;mode_now=ONLINE_SIMULATED;assert(open_entry()&&spawns==before+2&&fake_calls[3]==calls&&player_answers(0,"")&&poll_state()&&view_state()==0); // another Online mode: the entry
    mode_now=ONLINE_OFF;assert(open_entry()&&spawns==before+3&&player_answers(0,"")&&poll_state()&&view_state()==0);
    { static OnlineAddon bare;bare=fake_addon;addon_test_override=&bare;mode_now=ONLINE_COOP;ext_on_now=1; // an add-on without `details`, in Co-op with its session up: the entry opens, the add-on is not asked with an empty text
      assert(open_entry()&&spawns==before+4&&fake_calls[3]==calls&&player_answers(0,"")&&poll_state()&&view_state()==0);addon_test_override=&dets; }
    mode_now=ONLINE_COOP;ext_on_now=0;fake_ret[3]=2; }
  // The in-squad mode's button is the return button: no start. Create's own buffer (handler 1) is what the screen shows; nothing reported: an empty field.
  { d=(OnlineAddonDetails){.mode=ONLINE_ADDON_MODE_IN_SQUAD};unsigned starts=fake_starts;
    assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&open_mode==ONLINE_ADDON_MODE_IN_SQUAD&&!open_text[0]); // no passcode: an empty field, never a made-up code
    Cpu c={0};ST32((uint64_t)close_page+0x70,0);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;assert(!rt_native_ui_hook(9,&c)&&fake_starts==starts);hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
    fake_ret[2]=1;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&open_mode==ONLINE_ADDON_MODE_CREATED&&!strcmp(open_text,"31337"));fake_ret[2]=2;hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
    assert(confirm_option_fake(0xb)&&mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_OK,NULL)&&!online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&!open_text[0]); // OK, then details: refused, the screen has none
    hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); }
  // A session's code is that session's. Create in one session, then the join card in the next one shows no code of the old squad and copies nothing:
  // (0) the session ended and another began, the adapter looked in between; (1) it ended and began again between two looks (the flag was up both times);
  // (2) the same session: the code is shown again, the control.
  { unsigned clips=clip_calls,opens=details_opens;
    for(int v=0;v<3;++v){
     session_begins();fake_ret[2]=1;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&open_mode==ONLINE_ADDON_MODE_CREATED&&!strcmp(open_text,"31337"));fake_ret[2]=2;hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
     if(v==0){ext_on_now=0;session_begins();} // Leave, then the friends card: a new session with no code
     else if(v==1)ext_gen_now++; // a session that ended and began again unseen
     fake_ret[3]=1;ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;opens=details_opens;
     assert(state_hook(B+0x71631c)&&view_state()==0xf&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_IN_SQUAD);
     assert(v==2?!strcmp(open_text,"31337"):!open_text[0]);assert(clip_calls==clips);
     hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);ext_on_now=0;fake_ret[3]=2; }
    mode_now=ONLINE_COOP; }
  // A code shown while no session is up belongs to the next one: the add-on starts its session once players can see each other, often after the created
  // screen. (0) create (no session), then the session begins, then the join card: the code is shown again. (1) create (no session), Leave, then another
  // session (the friends card): no code of the dead attempt. (2) create (no session), a retry that times out (the add-on is told to leave), then a session: no code; (3) the same with the retry's screen left.
  { unsigned clips=clip_calls,opens=details_opens;
    for(int v=0;v<4;++v){
     ext_on_now=0;fake_ret[2]=1;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&open_mode==ONLINE_ADDON_MODE_CREATED&&!strcmp(open_text,"31337"));fake_ret[2]=2;
     if(v==1){Cpu cl={0};ST32((uint64_t)close_page+0x70,1);cl.x[19]=(uint64_t)close_page;cl.x[30]=B+0x715d78;assert(!rt_native_ui_hook(9,&cl));} // the Leave button
     hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
     if(v==2){fake_ret[2]=2;assert(confirm_option_fake(0xb));fake_now+=20000000000ull;assert(state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);} // a retry that times out: the add-on is told to leave
     if(v==3){fake_ret[2]=2;assert(confirm_option_fake(0xb));ST8((uint64_t)view_page+0x94,0x11);assert(!state_hook(B+0x71631c));ST8((uint64_t)view_page+0x94,0);} // a retry whose screen is left: the wait is dropped and the add-on told to leave
     session_begins();
     fake_ret[3]=1;ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;opens=details_opens;
     assert(state_hook(B+0x71631c)&&view_state()==0xf&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_IN_SQUAD);
     assert(v==0?!strcmp(open_text,"31337"):!open_text[0]);assert(clip_calls==clips);
     hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);ext_on_now=0;fake_ret[3]=2; }
    mode_now=ONLINE_COOP; }
  // The add-on gives the session that is up another passcode (a room made again): the in-squad screen shows that one, a long one on the clipboard. "" forgets
  // it, a text that is no passcode changes nothing, and a create's own passcode afterwards takes its place.
  { unsigned clips=clip_calls,opens;
    #define CREATE_OPEN() (fake_ret[2]=1,assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&open_mode==ONLINE_ADDON_MODE_CREATED),fake_ret[2]=2,hook(2,B+0x78bab4,0,0,&r),ST8((uint64_t)view_page+0x94,0))
    #define SQUAD_OPEN() (fake_ret[3]=1,ST8((uint64_t)view_page+0x94,0xe),dialog_answer=1,opens=details_opens,assert(state_hook(B+0x71631c)&&view_state()==0xf&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_IN_SQUAD))
    #define SQUAD_CLOSE() (hook(2,B+0x78bab4,0,0,&r),ST8((uint64_t)view_page+0x94,0),fake_ret[3]=2)
    session_begins();CREATE_OPEN();
    online_addon_session_passcode("4444");SQUAD_OPEN();assert(!strcmp(open_text,"4444")&&clip_calls==clips);SQUAD_CLOSE();
    online_addon_session_passcode("not one!");online_addon_session_passcode(NULL);SQUAD_OPEN();assert(!strcmp(open_text,"4444"));SQUAD_CLOSE();
    online_addon_session_passcode("D0000-11111-22222-33333-4");SQUAD_OPEN();assert(clip_calls==clips+1&&!strcmp(clip,"D0000-11111-22222-33333-4"));SQUAD_CLOSE();
    online_addon_session_passcode("");SQUAD_OPEN();assert(!open_text[0]&&clip_calls==clips+1);SQUAD_CLOSE();
    online_addon_session_passcode("5555");CREATE_OPEN();SQUAD_OPEN();assert(!strcmp(open_text,"31337"));SQUAD_CLOSE();
    #undef CREATE_OPEN
    #undef SQUAD_OPEN
    #undef SQUAD_CLOSE
    ext_on_now=0; }
  // The in-squad branch is the squad screen's decision (session_card), not an empty text: a join handed "" is an ordinary join unless the screen says in_squad.
  { extern int rt_native_ui_test_card_call(unsigned,const char *,unsigned,int);ModNativeDetails nd;
    session_begins();fake_ret[2]=1;assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&!strcmp(open_text,"31337"));fake_ret[2]=2;hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
    fake_ret[3]=1;
    assert(rt_native_ui_test_card_call(MOD_NATIVE_PLAY_PRIVATE,"",mod_native_ui_begin(),0)==1);mod_native_ui_details(&nd);assert(nd.mode==ONLINE_ADDON_MODE_JOINED&&!nd.passcode[0]); // empty text, no decision: the typed text (none)
    assert(rt_native_ui_test_card_call(MOD_NATIVE_PLAY_PRIVATE,NULL,mod_native_ui_begin(),0)==1);mod_native_ui_details(&nd);assert(nd.mode==ONLINE_ADDON_MODE_JOINED&&!nd.passcode[0]);
    assert(rt_native_ui_test_card_call(MOD_NATIVE_PLAY_PRIVATE,NULL,mod_native_ui_begin(),1)==1);mod_native_ui_details(&nd);assert(nd.mode==ONLINE_ADDON_MODE_IN_SQUAD&&!strcmp(nd.passcode,"31337")); // the decision: that session
    fake_ret[3]=2;ext_on_now=0; }
  // While a mod that is not for co-op runs, no card reaches the add-on: Create and Join end as a failure with the reason and ask no passcode,
  // Play with Friends shows it as the toast. A join for a session already up still shows that session.
  { extern int rt_native_ui_test_card_call(unsigned,const char *,unsigned,int);unsigned calls=fake_calls[1]+fake_calls[2]+fake_calls[3],asked=spawns;char why[80];
    kept_out=1;
    for(int card=2;card<4;++card){
     unsigned wait=mod_native_ui_begin();assert(rt_native_ui_test_card_call((unsigned)card,"ABC",wait,0)==2&&mod_native_ui_result()==MOD_NATIVE_FAILED);
     mod_native_ui_message(why,sizeof why);assert(!strcmp(why,"Not with this mod."));mod_native_ui_end(); }
    assert(confirm_option_fake(0xb)&&view_state()!=0&&state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);
    ST8((uint64_t)view_page+0x94,0xe);dialog_answer=1;assert(state_hook(B+0x71631c)&&spawns==asked&&view_state()==0xf&&state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);
    assert(rt_native_ui_test_card_call(MOD_NATIVE_PLAY_WITH_FRIENDS,NULL,0,0)==1);
    assert(fake_calls[1]+fake_calls[2]+fake_calls[3]==calls);
    kept_out=0; }
  // A long passcode does not fit the field: the field shows the add-on's short text (or nothing) and the whole code is on the clipboard.
  { const char *code="ABCDEFGH-12345";d=(OnlineAddonDetails){.passcode=code,.mode=ONLINE_ADDON_MODE_DEFAULT,.field="ABC-12"};unsigned clips=clip_calls;
    assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&!strcmp(open_text,"ABC-12")&&clip_calls==clips+1&&!strcmp(clip,code));hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
    d.field=NULL;assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&!open_text[0]&&clip_calls==clips+2&&!strcmp(clip,code));hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);
    d.passcode="ABC-12";d.field="NOPE";assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&!strcmp(open_text,"ABC-12")&&clip_calls==clips+2);hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); } // a code that fits is shown, not copied
  // A create buffer that is not passcode-shaped (a space, an underscore) is not refused: the screen opens with an empty field, no failure window, no leave.
  { unsigned leaves=fake_leaves,opens=details_opens;fake_ret[2]=1;snprintf(fake_pass,sizeof fake_pass,"ab c_d");
    assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens+1&&open_mode==ONLINE_ADDON_MODE_CREATED&&!open_text[0]&&fake_leaves==leaves);
    snprintf(fake_pass,sizeof fake_pass,"31337");fake_ret[2]=2;hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); }
  // The timer label is a row of the message table: written while the screen is open, put back when it closes.
  { d=(OnlineAddonDetails){.passcode="1234",.mode=ONLINE_ADDON_MODE_DEFAULT,.label="Players:"};assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&row_says(MESSAGE_LABEL_ROW,"Players:"));
    Cpu c={0};ST32((uint64_t)close_page+0x70,1);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;rt_native_ui_hook(9,&c);assert(row_says(MESSAGE_LABEL_ROW,NULL));hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); }
  // The squad screen the load's online prompt opened keeps the game's Start Game: no text call on Start.
  { d=(OnlineAddonDetails){.passcode="1234",.mode=ONLINE_ADDON_MODE_DEFAULT};load_squad_now=(uint64_t)view_page;unsigned starts=start_calls;
    assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&start_calls==starts);
    load_squad_now=0;Cpu c={0};ST32((uint64_t)close_page+0x70,1);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;rt_native_ui_hook(9,&c);hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0); }
  // The in-squad screen with no label and no status from the add-on: the menu's short label in the timer's label row and an empty countdown, put back when
  // it closes. A label or status of the add-on's own wins. Other modes keep the screen's own. A menu text longer than the row is not written.
  { Cpu c={0};ST32((uint64_t)close_page+0x70,1);c.x[19]=(uint64_t)close_page;c.x[30]=B+0x715d78;unsigned calls;
    #define IN_SQUAD_OPEN(det) (d=(det),confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c))
    #define IN_SQUAD_CLOSE() (rt_native_ui_hook(9,&c),hook(2,B+0x78bab4,0,0,&r),ST8((uint64_t)view_page+0x94,0))
    assert(IN_SQUAD_OPEN(((OnlineAddonDetails){.mode=ONLINE_ADDON_MODE_IN_SQUAD}))&&row_says(MESSAGE_LABEL_ROW,"In squad"));
    calls=status_calls;snprintf(status_text,sizeof status_text,"x");assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&status_calls==calls+1&&!status_text[0]);
    IN_SQUAD_CLOSE();assert(row_says(MESSAGE_LABEL_ROW,NULL));
    assert(IN_SQUAD_OPEN(((OnlineAddonDetails){.mode=ONLINE_ADDON_MODE_IN_SQUAD,.label="Players:",.status="2 / 4"}))&&row_says(MESSAGE_LABEL_ROW,"Players:"));
    calls=status_calls;assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&status_calls==calls+1&&!strcmp(status_text,"2 / 4"));IN_SQUAD_CLOSE();
    for(int m=ONLINE_ADDON_MODE_CREATED;m<=ONLINE_ADDON_MODE_JOINED;++m){ // created and joined: the screen's own label and countdown
     assert(IN_SQUAD_OPEN(((OnlineAddonDetails){.mode=m}))&&row_says(MESSAGE_LABEL_ROW,NULL));calls=status_calls;unsigned labels=label_calls;assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&status_calls==calls&&label_calls==labels);IN_SQUAD_CLOSE(); }
    // A label longer than the row is not written: the label pane is emptied instead, each frame, through the fade-out; the next open starts over.
    menu_label="A label longer than its row";assert(IN_SQUAD_OPEN(((OnlineAddonDetails){.mode=ONLINE_ADDON_MODE_IN_SQUAD}))&&row_says(MESSAGE_LABEL_ROW,NULL));
    calls=label_calls;snprintf(label_text,sizeof label_text,"x");assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&label_calls==calls+1&&!label_text[0]);
    rt_native_ui_hook(9,&c);assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&label_calls==calls+2);IN_SQUAD_CLOSE();menu_label="In squad";
    calls=label_calls;assert(IN_SQUAD_OPEN(((OnlineAddonDetails){.mode=ONLINE_ADDON_MODE_IN_SQUAD,.label="Players:"}))&&hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&label_calls==calls);IN_SQUAD_CLOSE();
    #undef IN_SQUAD_OPEN
    #undef IN_SQUAD_CLOSE
  }
  // A late details report after a timeout and a retry is refused: the retry's number settles it.
  { assert(confirm_option_fake(0xb));unsigned first=OPEN_WAIT;d=(OnlineAddonDetails){.passcode="1234",.mode=ONLINE_ADDON_MODE_DEFAULT};
    fake_now+=20000000000ull;assert(state_hook(B+0x71631c)&&view_state()==0x17);ST8((uint64_t)view_page+0x94,0);
    assert(!online_addon_report_details(first,&d)); // closed
    assert(confirm_option_fake(0xb)&&OPEN_WAIT!=first&&!online_addon_report_details(first,&d)&&mod_native_ui_result()==MOD_NATIVE_PENDING&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c));
    hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);while(mod_ui_intent_pop(&intent)){} }
  // Fields that are not valid refuse the whole report and change nothing.
  { assert(confirm_option_fake(0xb));
    const OnlineAddonDetails bad[]={{.passcode="bad code",.mode=-1},{.passcode="",.mode=-1},{.mode=3},{.mode=-2},{.field="1234567",.mode=-1},{.label="1234567890123456789012345",.mode=-1},{.status="123456789",.mode=-1},
                                    {.status="caf\xc3\xa9",.mode=-1},{.label="",.mode=-1},{.label="caf\xc3(",.mode=-1},{.field="caf\xc3\xa9!!!",.mode=-1},{.label="a\nb",.mode=-1}};
    for(unsigned i=0;i<sizeof bad/sizeof bad[0];++i)assert(!online_addon_report_details(OPEN_WAIT,&bad[i]));
    assert(!online_addon_report_details(OPEN_WAIT,NULL)&&mod_native_ui_result()==MOD_NATIVE_PENDING);
    const OnlineAddonDetails ok={.passcode="A-1",.mode=-1,.field="123456",.label="1234567890123",.status="12345678"};
    assert(!mod_native_ui_report_details("beta",OPEN_WAIT,&ok)&&mod_native_ui_report_details("alpha",OPEN_WAIT,&ok)&&state_hook(B+0x71631c));hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);while(mod_ui_intent_pop(&intent)){} }
  // An add-on without ONLINE_ADDON_DETAILS has no details screen: its answers stay the plain ones and nothing is opened. Its pending wait has the busy window like any other.
  { addon_test_override=&fake_addon;unsigned opens=details_opens,on=busy_ons,off=busy_offs;d.passcode="1234";
    assert(confirm_option_fake(0xb)&&busy_ons==on+1&&!online_addon_report_details(OPEN_WAIT,&d)&&mod_native_ui_addon_report(OPEN_WAIT,MOD_NATIVE_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0&&details_opens==opens&&busy_offs==off+1);
    assert(!online_addon_details_status("1 / 4"));while(mod_ui_intent_pop(&intent)){}
    addon_test_override=&dets; }
  // With no card routed to the add-on the hooks decline, open screen or not.
  { assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c)&&hook(7,B+0x715c84,0,0,&r));
    set_routes(OWN_SIM,OWN_GAME,OWN_SIM,OWN_GAME);assert(!hook(7,B+0x715c84,0,0,&r)&&!hook(8,B+0x715ca4,(uint64_t)view_page,0,&r));
    set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);while(mod_ui_intent_pop(&intent)){} }
  addon_test_override=&fake_addon;ST64((uint64_t)view_page+0x88,0);fake_ret[2]=fake_ret[3]=-1;
  confirms+=wakes-wakes_before; // the add-on's leave handler asked the mod (a native intent, one wake each)
 }
 // Rows that cannot be found (another language, or a modified table) fall back to the game's own text: 0x156c for Join, unchanged for Host.
 memset(fake_heap,0,sizeof fake_heap);unsigned before=region_calls;
 assert(fail_with(0xe,"First test text.")==0x156c&&fail_with(0xb,"Second test text.")==0x12f5&&region_calls>before);
 {unsigned posts=toast_posts;assert(mod_native_ui_toast("alpha","Hosting...")&&!state_hook(B+0x71631c)&&toast_posts==posts);} // the toast row cannot be found: the request is dropped, nothing is posted
 stock_table();before=region_calls; // the searches are limited: a table that appears later is not searched for again
 assert(fail_with(0xe,"First test text.")==0x156c&&region_calls==before);
 // A label row that cannot be found: nothing is written, and the details screen's label pane is emptied instead, beside the add-on's countdown text.
 memset((void *)(uintptr_t)row_pos[MESSAGE_LABEL_ROW],'z',message_text_row(MESSAGE_LABEL_ROW)->lang[0].length); // another language: the row holds other text
 {static OnlineAddon dets;dets=fake_addon;dets.flags=ONLINE_ADDON_DETAILS;addon_test_override=&dets;int ret=fake_ret[2];fake_ret[2]=2;uint64_t r=0;unsigned calls=label_calls,shown=status_calls;
  const OnlineAddonDetails d={.passcode="1234",.mode=ONLINE_ADDON_MODE_DEFAULT,.label="Players:",.status="2 / 4"};ST64((uint64_t)view_page+0x88,(uint64_t)view_page);
  assert(confirm_option_fake(0xb)&&online_addon_report_details(OPEN_WAIT,&d)&&state_hook(B+0x71631c));snprintf(label_text,sizeof label_text,"x");
  assert(hook(8,B+0x715ca4,(uint64_t)view_page,0,&r)&&label_calls==calls+1&&!label_text[0]&&status_calls==shown+1&&!strcmp(status_text,"2 / 4")&&((const char *)(uintptr_t)row_pos[MESSAGE_LABEL_ROW])[0]=='z');
  hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);ST64((uint64_t)view_page+0x88,0);fake_ret[2]=ret;addon_test_override=&fake_addon;while(mod_ui_intent_pop(&intent)){} }
 // A post whose argument is not in the caller's frame is left alone (and the replacement is spent).
 assert(confirm_option(0xe)&&mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,NULL)&&state_hook(B+0x71631c));
 {uint64_t arg=(uint64_t)view_page+0x200;ST16(arg+8,0x12f5);Cpu c={0};c.sp=arg+0x2000;c.x[1]=arg;c.x[30]=B+0x716cb8;assert(!rt_native_ui_hook(6,&c)&&LD16(arg+8)==0x12f5);}
 assert(confirm_option(0xe));
 fake_now+=20000000000ull-1;assert(state_hook(B+0x71631c)&&view_state()==0xf); // no answer: waits the full 20 seconds of real time...
 fake_now+=1;assert(state_hook(B+0x71631c));                                   // ...then gives up with the game's own failure message
 assert(view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c);
 // The timeout told the add-on to leave, once: with the Lua add-on behind it that is the mod's leave action (it carries no wait).
 assert(mod_ui_intent_pop(&intent)&&!strcmp(intent.action,"leave")&&!intent.wait&&!mod_ui_intent_pop(&intent));confirms++;
 ST8((uint64_t)view_page+0x94,0xc);assert(!state_hook(B+0x71631c)); // not waiting for a mod: the original state runs
 ST8((uint64_t)view_page+0x94,0);
 // One answer per wait: each wait has a number and the action of the card carries it. The answer of the attempt that timed out, handed back
 // late, settles neither the closed wait nor the retry's; the retry's own number does.
 {unsigned first=last_wait,leaves=fake_leaves;assert(first&&!mod_native_ui_report_message("alpha",first,MOD_NATIVE_OK,NULL)&&!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,NULL));
  assert(confirm_option(0xe)&&last_wait&&last_wait!=first&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(!mod_native_ui_report_message("alpha",first,MOD_NATIVE_OK,NULL)&&!mod_native_ui_addon_report(first,MOD_NATIVE_OK,NULL)&&!mod_native_ui_report_message("alpha",first,MOD_NATIVE_FAILED,"Late.")&&mod_native_ui_result()==MOD_NATIVE_PENDING);
  assert(state_hook(B+0x71631c)&&view_state()==0xf);
  assert(mod_native_ui_report_message("alpha",last_wait,MOD_NATIVE_OK,NULL)&&!mod_native_ui_report_message("alpha",last_wait,MOD_NATIVE_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0&&fake_leaves==leaves);
  assert(!mod_native_ui_report_message("alpha",last_wait,MOD_NATIVE_OK,NULL)); // answered and closed
  // A new attempt takes a number again. A report without the number is refused, even while the wait is open; the wait's own number settles it.
  assert(confirm_option(0xb)&&last_wait&&!mod_native_ui_report_message("alpha",0,MOD_NATIVE_OK,NULL)&&mod_native_ui_result()==MOD_NATIVE_PENDING&&state_hook(B+0x71631c)&&view_state()==0xc);
  assert(mod_native_ui_report_message("alpha",last_wait,MOD_NATIVE_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0);}
 ST8((uint64_t)view_page+0x94,0);
 // An owner that faulted at the dialog: the add-on's handler refuses, nothing is queued, and the wait ends as the game's failure window.
 ST8((uint64_t)view_page+0x94,0xb);dialog_answer=1;publish(MOD_FAULTED);assert(state_hook(B+0x71631c)&&view_state()==0xc&&!mod_ui_intent_pop(&intent));
 assert(state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5);ST8((uint64_t)view_page+0x94,0);publish(MOD_LOADED);
 // First card and second card have no action: Confirm is swallowed without animation or intent.
 animations=0;reroutes=unselects=0;
 assert(input(0,4,B+0x716338)&&!animations&&reroutes==1&&unselects==1&&!mod_ui_intent_pop(&intent));assert(!input(0,0,B+0x716338)); // answered by the game's unavailable message, highlight kept
 assert(input(1,4,B+0x716338)&&!animations&&reroutes==2&&unselects==1&&!mod_ui_intent_pop(&intent));assert(!input(1,0,B+0x716338));
 assert(input(7,4,B+0x716338)&&!animations&&!mod_ui_intent_pop(&intent));assert(!input(7,0,B+0x716338)); // corrupt selection
 // An owner that faulted gets nothing: the game's dialog still opens for the card (the handler refuses at Confirm, above), and no intent is queued.
 publish(MOD_FAULTED);
 assert(!input(2,4,B+0x716338)&&!animations&&!mod_ui_intent_pop(&intent));assert(!input(2,0,B+0x716338));
 publish(MOD_LOADED);
 // The Mods overlay session plays no part: opening and closing it neither queues nor drops a native intent.
 mod_ui_interaction(1);mod_ui_interaction(0);
 assert(!input(2,4,B+0x716338)&&!mod_ui_intent_pop(&intent));assert(!input(2,0,B+0x716338));assert(wakes==confirms); // each accepted intent woke the worker once

 // The card hooks follow the Online mode's routing (runtime/native_ui_adapter.c card_route): one card at a time is ext, sim or game while another card
 // stays ext, so the screen is still ours. ext calls the add-on's handler, sim leaves the game's own code to run (the hook returns 0),
 // game takes the offline refusal toast (the game's own handler answers as the friends option). Verified here only in this fixture.
 {
  static const int opt[4]={OPT_QUICK,OPT_FRIENDS,OPT_CREATE,OPT_PASSCODE};
  uint64_t Q=B+0x7174a4;
  ST64((uint64_t)view_page+0x88,(uint64_t)view_page+0x300);hook(2,B+0x78bab4,0,0,&r);ST8((uint64_t)view_page+0x94,0);publish(MOD_LOADED);
  fake_ret[1]=fake_ret[2]=fake_ret[3]=2;
  for(unsigned card=0;card<4;++card)for(int route=OWN_GAME;route<=OWN_EXT;++route){
   set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);route_table[opt[card]]=route;
   unsigned calls[4]={0,fake_calls[1],fake_calls[2],fake_calls[3]},rr=reroutes,anim=animations;int ext=route==OWN_EXT;
   int swallowed=press(card),yes=online_input(card,Q,&r);
   assert(swallowed==(route==OWN_GAME||(ext&&card<2)));                      // sim: the game's handler runs; ext create and join: the game raises its dialog
   assert(yes==(ext&&card>=2));                                              // the online check answers yes only for an ext create or join card
   assert(reroutes==rr+(route==OWN_GAME||(ext&&card==0)));                    // the toast road: game cards, and the first card (no handler in the struct)
   assert(animations==anim+(ext&&card==1));                                   // an accepted press is shown
   for(unsigned k=1;k<4;++k)assert(fake_calls[k]==calls[k]+(ext&&card==1&&k==1)); // only the friends option reaches a handler from the input hook
  }
  // The friends option under ext: pending and done show the press, a refusal falls to the toast road.
  set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);
  { unsigned anim=animations,rr=reroutes;fake_ret[1]=1;assert(press(1)&&animations==anim+1&&reroutes==rr);fake_ret[1]=0;assert(press(1)&&animations==anim+1&&reroutes==rr+1);fake_ret[1]=2; }
  // The dialog states are taken over only for an ext card; sim and game leave them to the game's own code (the dialog is not even polled).
  for(unsigned card=2;card<4;++card)for(int route=OWN_GAME;route<=OWN_SIM;++route){
   set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);route_table[opt[card]]=route;
   ST8((uint64_t)view_page+0x94,card==2?0xb:0xe);dialog_answer=1;unsigned polls=answer_polls;
   assert(!state_hook(B+0x71631c)&&view_state()==(card==2?0xbu:0xeu)&&answer_polls==polls);ST8((uint64_t)view_page+0x94,0);
  }
  set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);
  // Create: the handler gets the size of the passcode buffer. 2 is pending: the mod answers later. 1 is done now and the wait ends ok; 0 is the game's create-failed window.
  { unsigned calls=fake_calls[2];fake_ret[2]=2;
    assert(confirm_option_fake(0xb)&&fake_cap==ONLINE_ADDON_PASSCODE_MAX+1&&fake_calls[2]==calls+1&&mod_native_ui_result()==MOD_NATIVE_PENDING&&!mod_ui_intent_pop(&intent));
    assert(state_hook(B+0x71631c)&&view_state()==0xc);
    assert(mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,NULL)&&state_hook(B+0x71631c)&&view_state()==0);
    fake_ret[2]=1;
    assert(confirm_option_fake(0xb)&&fake_calls[2]==calls+2&&mod_native_ui_result()==MOD_NATIVE_OK&&state_hook(B+0x71631c)&&view_state()==0);
    fake_ret[2]=0;
    assert(confirm_option_fake(0xb)&&fake_calls[2]==calls+3&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5&&!mod_ui_intent_pop(&intent));ST8((uint64_t)view_page+0x94,0);
    fake_ret[2]=2; }
  // Join: 1 is done now; 0 is the game's squad-not-found window; 2 is pending. No passcode is typed in this piece: the handler gets "".
  { unsigned calls=fake_calls[3];
    fake_ret[3]=1;assert(confirm_option_fake(0xe)&&fake_calls[3]==calls+1&&!strcmp(fake_text,"4242")&&mod_native_ui_result()==MOD_NATIVE_OK&&state_hook(B+0x71631c)&&view_state()==0);
    fake_ret[3]=0;assert(confirm_option_fake(0xe)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c&&!mod_ui_intent_pop(&intent));ST8((uint64_t)view_page+0x94,0);
    fake_ret[3]=2;assert(confirm_option_fake(0xe)&&mod_native_ui_result()==MOD_NATIVE_PENDING&&state_hook(B+0x71631c)&&view_state()==0xf);
    assert(mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_FAILED,NULL)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x156c);ST8((uint64_t)view_page+0x94,0);
    fake_ret[3]=-1; }
  // Without an add-on registered the create and join cards have no handler: the dialog is not raised, nothing is asked and each press gets the game's offline toast.
  { addon_test_override=NULL;unsigned rr=reroutes,calls=fake_calls[2];assert(press(2)&&press(3)&&reroutes==rr+2&&fake_calls[2]==calls&&!online_input(2,Q,&r));
    addon_test_override=&fake_addon;hook(2,B+0x78bab4,0,0,&r);fake_ret[2]=-1; }
  // A card the add-on owns but has no handler for (the create and passcode bits set, the handlers NULL) goes the way of a game-owned card: the
  // game's offline toast, not a swallowed Confirm. The dialog is not raised for it, nothing is asked of the add-on and no intent is queued.
  { static const OnlineAddon bare={.size=sizeof(OnlineAddon),.name="bare",.options=(1u<<OPT_FRIENDS)|(1u<<OPT_CREATE)|(1u<<OPT_PASSCODE)};
    addon_test_override=&bare;set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);
    for(unsigned card=1;card<4;++card){unsigned rr=reroutes,anim=animations,asked=fake_calls[1]+fake_calls[2]+fake_calls[3],un=unselects;
     assert(press(card)&&reroutes==rr+1&&animations==anim&&unselects==un+(card!=1)&&fake_calls[1]+fake_calls[2]+fake_calls[3]==asked&&!online_input(card,Q,&r)&&!mod_ui_intent_pop(&intent));}
    addon_test_override=&fake_addon;set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);hook(2,B+0x78bab4,0,0,&r); }
  // With no card on ext every squad screen hook declines; with one card on ext the screen is ours again.
  {
    const int none[3][4]={{OWN_SIM,OWN_SIM,OWN_SIM,OWN_SIM},{OWN_GAME,OWN_GAME,OWN_GAME,OWN_GAME},{OWN_SIM,OWN_GAME,OWN_SIM,OWN_GAME}};
    for(unsigned t=0;t<3;++t){set_routes(none[t][0],none[t][1],none[t][2],none[t][3]);unsigned reads=pad_reads,polls=answer_polls;
     assert(!hook(1,B+0x78b8e4,0,0,&r)&&!hook(1,B+0x6afef4+4,0,0,&r)&&!online_input(2,Q,&r)&&!hook(2,B+0x78bab4,0,0,&r)&&!hook(3,B+0x71632c,0,0,&r));
     assert(!input(2,4,B+0x716338)&&!input(0,4,B+0x716338)&&!input(1,4,B+0x716338)&&pad_reads==reads);input(0,0,B+0x716338);
     ST8((uint64_t)view_page+0x94,0xb);dialog_answer=1;assert(!state_hook(B+0x71631c)&&view_state()==0xb&&answer_polls==polls);ST8((uint64_t)view_page+0x94,0);}
    set_routes(OWN_SIM,OWN_GAME,OWN_SIM,OWN_EXT);assert(hook(2,B+0x78bab4,0,0,&r)&&r==1&&hook(3,B+0x71632c,0,0,&r));
set_routes(OWN_EXT,OWN_EXT,OWN_EXT,OWN_EXT);hook(2,B+0x78bab4,0,0,&r); }
  ST64((uint64_t)view_page+0x88,0);ST8((uint64_t)view_page+0x94,0);
 }

 session_rows_cases();
 // Shutdown withdraws the registration: hooks decline, intents are refused.
 mod_native_ui_invalidate();
 // A native add-on's session outlives the mod worker (a state only native code can reach: no Lua call turns the session on): the registry is cleared, and the screens still follow online_ext_on(), the one session flag.
 ext_on_now=1;assert(rows_answer(1));ext_on_now=0;assert(rows_answer(0));
 assert(hook(1,B+0x78b8e4,0,0,&r)&&online_input(2,B+0x7174a4,&r)); // the route does not change: the native add-on keeps the screen
 assert(confirm_option_fake(0xb)&&state_hook(B+0x71631c)&&view_state()==0x17&&post_message(B+0x716cb8,0x12f5)==0x12f5);ST8((uint64_t)view_page+0x94,0); // the Lua add-on's handler now refuses: the game's failure window
 assert(!mod_native_ui_confirm(2)&&!mod_native_ui_report_message("alpha",OPEN_WAIT,MOD_NATIVE_OK,NULL)&&!mod_native_ui_toast("alpha","Hello"));
 mod_native_ui_reset();assert(!strcmp(mod_native_ui_register_addon(&request),"unsupported"));
 // A native intent from a stopped host or an unknown action is refused.
 mod_native_ui_support(1);addon_test_override=NULL;addon_test_forget();assert(!mod_native_ui_register_addon(&request));assert(!mod_ui_native_intent_submit("alpha","missing",0,NULL)&&!mod_ui_native_intent_submit("beta","host",0,NULL));
 mod_ui_shutdown();assert(!mod_ui_native_intent_submit("alpha","host",0,NULL));
 assert(busy_ons==busy_offs); // every busy window a case opened was closed again
 // The squad screen's first card: in Co-op the first one the add-on serves with a handler (Play with Friends, else Create, else Private);
 // the game's first card in every other case (no card of the add-on's, no handler, Hybrid, Simulated, Off).
 {static const OnlineAddon no_friends={.size=sizeof(OnlineAddon),.name="nf",.options=(1u<<OPT_CREATE)|(1u<<OPT_PASSCODE),.create=fake_create,.join=fake_join,.leave=fake_leave};
  addon_test_override=&fake_addon;
  mode_now=ONLINE_COOP;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);assert(rt_native_ui_first_card()==MOD_NATIVE_PLAY_WITH_FRIENDS);
  set_routes(OWN_SIM,OWN_GAME,OWN_EXT,OWN_EXT);assert(rt_native_ui_first_card()==MOD_NATIVE_CREATE_PRIVATE); // the built-in add-on's two cards
  set_routes(OWN_SIM,OWN_GAME,OWN_GAME,OWN_EXT);assert(rt_native_ui_first_card()==MOD_NATIVE_PLAY_PRIVATE);
  set_routes(OWN_GAME,OWN_GAME,OWN_GAME,OWN_GAME);assert(rt_native_ui_first_card()==MOD_NATIVE_QUICK_ASSIGNMENT);
  addon_test_override=&no_friends;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);assert(rt_native_ui_first_card()==MOD_NATIVE_CREATE_PRIVATE);
  addon_test_override=&fake_addon;
  for(int m=ONLINE_OFF;m<=ONLINE_HYBRID;m++){mode_now=m;set_routes(OWN_SIM,OWN_EXT,OWN_EXT,OWN_EXT);assert(rt_native_ui_first_card()==(m==ONLINE_COOP?MOD_NATIVE_PLAY_WITH_FRIENDS:MOD_NATIVE_QUICK_ASSIGNMENT));}
  addon_test_override=NULL;addon_test_forget();mode_now=ONLINE_COOP;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);assert(rt_native_ui_first_card()==MOD_NATIVE_QUICK_ASSIGNMENT);}
 // The connect step is answered for the add-on in Co-op; in Hybrid it stays simulated online's.
 {addon_test_override=&fake_addon;mode_now=ONLINE_COOP;route_table[OPT_CONNECT]=OWN_GAME;set_routes(OWN_GAME,OWN_EXT,OWN_EXT,OWN_EXT);
  assert(hook(1,B+0x78b8e4,0,0,&r)&&r==1);
  route_table[OPT_CONNECT]=OWN_SIM;mode_now=ONLINE_HYBRID;set_routes(OWN_SIM,OWN_EXT,OWN_EXT,OWN_EXT);assert(!hook(1,B+0x78b8e4,0,0,&r));}
 puts("native ui adapter: callers, story/online/flag/idle answers, confirm edge, animation, inert options, owner fault, withdrawal, first card");
}
