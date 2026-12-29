// Checked XCX DE 2.0.0 main-menu child adapters: up to two rows after the Online row's five (a registered mod page,
// mod_menu.c, and the runtime's own, mod_menu_runtime_row) and, after Intel's six, Feats (feats.c) and the mods' pages
// (mod_screen.h): nine rows at most, all that a list shows. They share one copy of the eight parent rows, and either list
// can be installed without the other. All guest access is synchronous on the menu's own thread.
#include "host.h"
#include "mod_menu.h"
#include "mod_screen.h"
#include "feats.h"
#include "feats_tutorial.h"
#include "ui_text.h"
#include "test_hooks.h"
#include <stdatomic.h>
#include <string.h>
#if __has_include("mod_menu_config.h")
#include "mod_menu_config.h"
#else
#define MOD_MENU_HOOKS 0
#endif
extern const char rt_game_name[];
#define MAIN 0x7000000000ull
// The game's tables (docs/menu-rows.md): eight parent rows, the Online row's five children, the Intel row's six.
#define PARENTS (MAIN+0x2763140)
#define ONLINE_KIDS (MAIN+0x2762e10)
#define INTEL_KIDS (MAIN+0x2762f00)
enum {INTEL_ROW=4,ONLINE_ROW=5};
static atomic_flag init_lock=ATOMIC_FLAG_INIT;
static atomic_uintptr_t storage;
// Eight parent descriptors, the five Online children and up to two rows of ours, two copied captions and two stand-in
// message words, process lifetime. The rows of ours: the registered mod page's (MOD_ROW, a child index), then the
// runtime's own (mod_menu_runtime_row: RUNTIME_ROW). After them Intel's six children, Feats and the pages of mods, their
// captions and their words. A block is built for one set of rows; another set gets a new one, so a list the menu still
// holds stays as it was built.
#define PARENTS_SIZE (8*0x30)
#define CHILDREN_SIZE (7*0x30)
#define CAPTIONS (PARENTS_SIZE+CHILDREN_SIZE)
#define WORDS (CAPTIONS+2*48)
#define LAYOUT (WORDS+16)
#define INTEL (LAYOUT+16)
enum {INTEL_OWN=6,INTEL_MORE=1+MOD_ROWS_INTEL};
#define INTEL_CAPTION (INTEL+(INTEL_OWN+INTEL_MORE)*0x30)
#define INTEL_WORD (INTEL_CAPTION+INTEL_MORE*64)
#define BLOCK_SIZE (INTEL_WORD+INTEL_MORE*8)
// A page's row runs Intel's own plain parent handler (main+0x838fc0) with PAGE_TAG and its place among the pages as the
// `this` adjustment, for the hook at that handler's entry (rt_mod_screen_row). The game's objects lie on 8 bytes.
enum {PAGE_TAG=3};   // below it: the runtime's own rows, which go through the same handler (Feats: FEATS_ROW_TAG, rt_feats_row)
_Static_assert(PAGE_TAG+MOD_ROWS_INTEL<=8,"the tag is below the menu's alignment");
_Static_assert(INTEL_OWN+INTEL_MORE<=9,"a list shows nine rows");
_Static_assert(FEATS_ROW_TAG<PAGE_TAG,"Feats has a tag of its own");
// The runtime's row runs the game's plain parent handler (main+0x838fcc, which answers every op but 3) with a `this`
// adjusted by one byte. No object of the game sits at an odd address, so the handler's hook (rt_mod_menu_row) knows
// the row by it and answers for it: op 0 shown, op 1 enabled (the list builder main+0x83a180 greys a row whose op 1 is
// false, main+0x66bf80, and its press guard main+0x83b998 refuses it with the game's own sound). The press itself is
// rt_mod_menu_select's. The adjustment is stored shifted left by one, bit 0 clear (not virtual).
#define RUNTIME_THIS 1
// The runtime row's op 1 as the list builder drew it (main+0x83a180 asks at main+0x83a348, returning to BUILDER_ASKS),
// -1 before a build. The row's answer can change while the list is open (co-op's range: its update runs under the
// open main menu, #687), so the press guard main+0x83b998 and rt_mod_menu_select take the drawn answer: a row drawn
// greyed is refused with the game's sound and a row drawn white is chosen. The next build asks again.
#define BUILDER_ASKS (MAIN+0x83a34c)
static atomic_int row_drawn=-1;
int rt_mod_menu_capable(void){return MOD_MENU_HOOKS&&!strcmp(rt_game_name,"2.0.0");}
static int readable(uint64_t p,uint64_t n){RtMemoryInfo i;return p&&n&&p<=UINT64_MAX-n&&!mem_query(p,&i)&&p>=i.base&&p-i.base<=i.size&&n<=i.size-(p-i.base)&&(i.perm&1);}
static int installed(uint64_t c,uint64_t block){return block&&readable(c,0x1568)&&LD64(c+0x10c0)==block&&LD32(c+0x10c8)==8;}
// The child index of a row of ours in a block, or -1: mod 0, runtime 1 (Online).
static int row_at(uint64_t b,int which){return b?(int)(int32_t)LD32(b+LAYOUT+4*which):-1;}
static int online_matches(void){
 const uint64_t cb[]={0x838324,0x838404,0x83851c,0x838604,0x8386e4};const unsigned ids[]={0x120d,0x14cf,0x120b,0x3bf,0x14d0};
 uint64_t online=PARENTS+ONLINE_ROW*0x30;
 int ok=readable(ONLINE_KIDS,5*0x30)&&LD64(online)==MAIN+0x838fcc&&LD64(online+8)==0&&LD16(online+0x10)==0x1256&&LD64(online+0x18)==ONLINE_KIDS&&LD32(online+0x20)==5&&LD8(online+0x28)==0;
 for(int j=0;j<5&&ok;++j)ok=LD64(ONLINE_KIDS+j*0x30)==MAIN+cb[j]&&LD64(ONLINE_KIDS+j*0x30+8)==0&&LD16(ONLINE_KIDS+j*0x30+0x10)==ids[j];
 return ok;
}
// Intel's six children, built by main+0x836368; Achievements (label 0x120e) is the last.
static int intel_matches(void){
 const uint64_t cb[]={0x837ca8,0x837d28,0x837ed0,0x8380a0,0x838144,0x8381c4};const unsigned ids[]={0x3a6,0x3ad,0x3ba,0x3ae,0x1199,0x120e};
 uint64_t intel=PARENTS+INTEL_ROW*0x30;
 int ok=readable(INTEL_KIDS,6*0x30)&&LD64(intel)==MAIN+0x838fc0&&LD64(intel+8)==0&&LD16(intel+0x10)==0x3a7&&LD64(intel+0x18)==INTEL_KIDS&&LD32(intel+0x20)==6&&LD8(intel+0x28)==0;
 for(int j=0;j<6&&ok;++j)ok=LD64(INTEL_KIDS+j*0x30)==MAIN+cb[j]&&LD64(INTEL_KIDS+j*0x30+8)==0&&LD16(INTEL_KIDS+j*0x30+0x10)==ids[j];
 return ok;
}
// How many pages Intel's list has in a block.
static int pages_of(uint64_t b){return b?(int)LD32(b+LAYOUT+8):0;}
// Whether it has the Feats row, ahead of them.
static int feats_of(uint64_t b){return b?(int)LD32(b+LAYOUT+12):0;}
// UTF-8 text cut to fit n bytes with its terminator, never inside a character.
static void caption(uint64_t to,const char *s,size_t n){size_t k=strlen(s);if(k>n-1){k=n-1;while(k&&((unsigned char)s[k]&0xc0)==0x80)--k;}memcpy((void*)(uintptr_t)to,s,k);ST8(to+k,0);}
void rt_mod_menu_install(uint64_t c){
 mod_menu_invalidate();atomic_store_explicit(&row_drawn,-1,memory_order_release);ModMenuEntry e;if(!rt_mod_menu_capable()||!readable(c,0x1568))return;
 mod_screen_rows_update();
 int mod=mod_menu_snapshot(&e),pages=mod_screen_rows(MOD_LIST_INTEL),feats=!!feats_on();const ModMenuRow *own=mod_menu_runtime_row_get();
 if(!mod&&!own&&!pages&&!feats)return;
 if(atomic_flag_test_and_set_explicit(&init_lock,memory_order_acquire))return;
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire);
 // The game's own table, held by the menu now or replaced by an earlier block of ours; anything else (a changed table)
 // installs nothing. The Online and the Intel rows are checked apart, so one can be installed without the other.
 uint64_t held=LD64(c+0x10c0);
 if(LD32(c+0x10c8)!=8||(held!=PARENTS&&(!b||held!=b))||!readable(PARENTS,PARENTS_SIZE))goto done;
 if((mod||own)&&!online_matches())mod=0,own=NULL;
 if((pages||feats)&&!intel_matches()){pages=feats=0;static int said;if(!said)said=1,rt_log("mods menu: Intel's rows are not the checked 2.0.0 table; no Feats row and no row for a mod's page");}
 if(!mod&&!own&&!pages&&!feats)goto done;
 if(b&&((row_at(b,0)>=0)!=mod||(row_at(b,1)>=0)!=(own!=NULL)||pages_of(b)!=pages||feats_of(b)!=feats))b=0;   // another set of rows: another block
 if(!b){
  void *owned=mem_kernel_alloc(BLOCK_SIZE,16);if(!owned)goto done;
  memset(owned,0,BLOCK_SIZE);b=(uint64_t)(uintptr_t)owned;memcpy(owned,(void*)(uintptr_t)PARENTS,PARENTS_SIZE);
  int n=5,mod_at=-1,own_at=-1;
  if(mod||own){
   memcpy((char*)owned+PARENTS_SIZE,(void*)(uintptr_t)ONLINE_KIDS,5*0x30);
   if(mod){mod_at=n++;uint64_t row=b+PARENTS_SIZE+mod_at*0x30;ST64(row,MAIN+0x838fcc);ST16(row+0x10,0x1256);caption(b+CAPTIONS,e.label,48);ST64(b+WORDS,1);}
   if(own){own_at=n++;uint64_t row=b+PARENTS_SIZE+own_at*0x30;ST64(row,MAIN+0x838fcc);ST64(row+8,RUNTIME_THIS<<1);ST16(row+0x10,0x1256);caption(b+CAPTIONS+48,own->label,48);ST64(b+WORDS+8,1);}
   ST64(b+ONLINE_ROW*0x30+0x18,b+PARENTS_SIZE);ST32(b+ONLINE_ROW*0x30+0x20,(uint32_t)n);
   rt_log("mods menu: owned Online child descriptors ready (%d rows)",n);
  }
  if(feats||pages){
   // Feats, then the pages: the plain parent handler with a mark of ours as the this adjustment, which the hooks at its entry answer for.
   memcpy((void*)(uintptr_t)(b+INTEL),(void*)(uintptr_t)INTEL_KIDS,INTEL_OWN*0x30);
   for(int k=0;k<feats+pages;++k){
    uint64_t row=b+INTEL+(INTEL_OWN+k)*0x30,tag=k<feats?FEATS_ROW_TAG:PAGE_TAG+k-feats;
    ST64(row,MAIN+0x838fc0);ST64(row+8,tag<<1);ST16(row+0x10,0x3a7);ST64(b+INTEL_WORD+8*k,1);
   }
   ST64(b+INTEL_ROW*0x30+0x18,b+INTEL);ST32(b+INTEL_ROW*0x30+0x20,(uint32_t)(INTEL_OWN+feats+pages));
   rt_log("mods menu: owned Intel child descriptors ready (%d rows)",INTEL_OWN+feats+pages);
  }
  ST32(b+LAYOUT,(uint32_t)mod_at);ST32(b+LAYOUT+4,(uint32_t)own_at);ST32(b+LAYOUT+8,(uint32_t)pages);ST32(b+LAYOUT+12,(uint32_t)feats);
  atomic_store_explicit(&storage,(uintptr_t)b,memory_order_release);
 }
 // each build: the game's language can have changed
 if(feats)caption(b+INTEL_CAPTION,folder_text(&feats_row_text,0),64);
 for(int k=0;k<pages;++k)caption(b+INTEL_CAPTION+64*(feats+k),mod_screen_label(MOD_LIST_INTEL,k),64);
 ST64(c+0x10c0,b);
 if(mod||own)rt_log("mods menu: installed %s Online row%s",mod&&own?"two extra":"an extra",mod&&own?"s":"");
 if(feats)rt_log("feats: installed its Intel row");
 if(pages)rt_log("mod screen: %d Intel row%s",pages,pages>1?"s":"");
done:
 atomic_flag_clear_explicit(&init_lock,memory_order_release);
}
uint64_t rt_mod_menu_message(uint64_t view,uint64_t level,uint64_t span,uint64_t offset,uint64_t original){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire),c=view-0x98;
 if(level!=1||!installed(c,b))return original;
 unsigned row=LD32(c+0x1108);
 if(row==INTEL_ROW&&span==b+INTEL_ROW*0x30+0x18&&offset>=INTEL_OWN*0x30&&offset<(uint64_t)(INTEL_OWN+feats_of(b)+pages_of(b))*0x30&&offset%0x30==0)return b+INTEL_WORD+8*(offset/0x30-INTEL_OWN);
 if(row!=ONLINE_ROW||span!=b+ONLINE_ROW*0x30+0x18)return original;
 for(int which=0;which<2;++which)if(row_at(b,which)>=0&&offset==(uint64_t)row_at(b,which)*0x30)return b+WORDS+8*which;
 return original;
}
uint64_t rt_mod_menu_label(uint64_t view,uint64_t level,uint64_t visible,uint64_t message){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire),c=view-0x98;
 if(level!=1||visible>=9||!installed(c,b))return 0;
 unsigned row=LD32(c+0x1108);
 const int intel=row==INTEL_ROW,n=intel?feats_of(b)+pages_of(b):row==ONLINE_ROW?2:0;
 for(int which=0;which<n;++which){
  const int at=intel?INTEL_OWN+which:row_at(b,which);
  if(at<0)continue;
  uint64_t word=intel?b+INTEL_WORD+8*which:b+WORDS+8*which,cap=intel?b+INTEL_CAPTION+64*which:b+CAPTIONS+48*which;
  if(message!=word&&(visible>=LD32(c+0x1188)||(int)LD32(c+0x1160+visible*4)!=at))continue;
  // The game menu reader (test hook) logs what the row shows; the label setter has just recorded the placeholder.
  if(TEST_HOOKS_ON())game_menu_label_text((uint32_t)level,(uint32_t)visible,(const char*)(uintptr_t)cap);
  return cap;
 }
 return 0;
}
int rt_mod_menu_select(uint64_t c){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire);
 if(!installed(c,b)||LD32(c+0x10b0)!=3||LD32(c+0xda8)!=1||LD32(c+0x1108)!=5)return 0;
 unsigned visible=LD32(c+0x1190);if(visible>=9||visible>=LD32(c+0x1188))return 0;
 for(int which=0;which<2;++which){
  int at=row_at(b,which);
  if(at<0||LD64(c+0x1198)!=b+PARENTS_SIZE+at*0x30||(int)LD32(c+0x1160+visible*4)!=at)continue;
  // Installed synthetic rows never fall into the original guest action lifecycle, even after owner loss. The game's
  // guard (main+0x83b998) has asked the row's op 1 before this and refused a greyed row with its own sound.
  if(which==0){int accepted=mod_menu_request();rt_log("mods menu: requested registered page (%s)",accepted?"accepted":"unavailable");}
  else{const ModMenuRow *own=mod_menu_runtime_row_get();int drawn=atomic_load_explicit(&row_drawn,memory_order_acquire);
   if(own&&(drawn>=0?drawn:(!own->enabled||own->enabled()))&&own->choose)own->choose();rt_log("mods menu: chose the runtime's row");}
  return 1;
 }
 return 0;
}
// The plain parent handler main+0x838fcc (hook at its entry): the runtime's row, known by its odd `this`, gets its
// callbacks' answers to ops 0 and 1 (its press is rt_mod_menu_select's); every other row the handler's own. 1 when
// answered, in x0.
int rt_mod_menu_row(Cpu *c){
 if(!(c->x[0]&1))return 0;
 const ModMenuRow *own=mod_menu_runtime_row_get();unsigned op=(unsigned)c->x[1];
 int yes=op!=3;
 if(own){
  if(op==0)yes=!own->shown||own->shown();
  else if(op==1){
   if(c->x[30]==BUILDER_ASKS){yes=!own->enabled||own->enabled();atomic_store_explicit(&row_drawn,yes,memory_order_release);}
   else{int drawn=atomic_load_explicit(&row_drawn,memory_order_acquire);yes=drawn>=0?drawn:(!own->enabled||own->enabled());}
  }
 }
 c->x[0]=(uint64_t)yes;return 1;
}
// Intel's plain parent handler main+0x838fc0 (hook at its entry): a page's row, known by its tag, is answered here, its
// press too; every other row by the handler. 1 when answered, in x0.
int rt_mod_screen_row(Cpu *c){
 const int i=(int)(c->x[0]&7)-PAGE_TAG;
 if(i<0||i>=MOD_ROWS_INTEL)return 0;
 c->x[0]=(uint64_t)mod_screen_answer(MOD_LIST_INTEL,i,(uint32_t)c->x[1]);return 1;
}
void rt_mod_menu_invalidate(void){mod_menu_invalidate();}
