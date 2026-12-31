#include "mod_internal.h"
#include "mod_page.h"
#include "mod_was.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
// What runtime/mod_was.c asks of the game: the mods folder and its files.
static const char *mods_root;
const char *romfs_mods_dir(void){return mods_root;}
void rt_log(const char *fmt,...){va_list a;va_start(a,fmt);vprintf(fmt,a);va_end(a);puts("");}
int plat_file_stat(const char *path,int64_t *size,int64_t *mtime){
    struct stat st;if(stat(path,&st)||!S_ISREG(st.st_mode))return 0;
    *size=st.st_size;*mtime=0;return 1;
}
uint8_t *plat_file_read(const char *path,uint64_t *size){
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    uint8_t *text=malloc(65536);*size=text?fread(text,1,65536,f):0;fclose(f);return text;
}
static void report(const char *s){puts(s);}
static void dump(void) {
    ModSnapshot *s=malloc(sizeof *s);mod_ui_snapshot(s);
    printf("snapshot pending=%d\n",s->pending);
    for(int i=0;i<s->count;++i){ModView *m=&s->mods[i];printf("view %s %d %d\n",m->id,m->status,m->field_count);
        if(m->diagnostic[0])printf("diagnostic %s %s\n",m->id,m->diagnostic);
        printf("dirty %s %d\n",m->id,m->persistence_dirty);
        if(m->save_note[0])printf("save %s %s\n",m->id,m->save_note);
        for(int j=0;j<m->field_count;++j)printf("field %s %s %d %d\n",m->id,m->fields[j].id,m->fields[j].type,m->fields[j].value);
        if(m->page_version==2){   // a version 2 page (runtime/mod_page.h): its sections and the fields' v2 parts
            printf("page %s %d sections %d\n",m->id,m->page_version,m->section_count);
            for(int j=0;j<m->field_count;++j){const ModField *f=&m->fields[j];printf("v2 %s %s section %d next %d start %d shown %d %d\n",m->id,f->id,f->section,f->next_start,f->start_value,f->shown_field,f->shown_value);}
            char text[256];if(mod_ui_text(m->id,"fr",m->field_count?m->fields[0].id:"title",text,sizeof text))printf("text %s fr %s\n",m->id,text);
        }
    }free(s);
}
// MOD_JSON_PAGE=<mod>: that mod's mod.json declares a page (runtime/mod_data_pages.c in the game), whose field
// "pace" is the enum option "brisk" (index 1) and "on" the bool true.
static int json_declared(const char *mod){const char *p=getenv("MOD_JSON_PAGE");return p&&!strcmp(p,mod);}
static int json_value(const char *mod,const char *field,int *type,int *value,char *option,size_t cap){
    if(!json_declared(mod))return 0;
    if(!strcmp(field,"pace")){*type=MOD_ENUM;*value=1;snprintf(option,cap,"brisk");return 1;}
    if(!strcmp(field,"on")){*type=MOD_BOOL;*value=1;snprintf(option,cap,"%s","");return 1;}
    return 0;
}
// MOD_NOTES_OTHER: the notes about stored values are in another language, as with a menu that is not English.
static const char *other_language(int note){return note==MOD_NOTE_UNFIT?"other %d":"other";}
int main(int argc,char **argv) {
    if(argc<3)return 2;
    if(getenv("MOD_NOTES_OTHER"))mod_settings_texts(other_language);
    if(getenv("MOD_JSON_PAGE"))mod_page_hooks(json_declared,json_value);mod_ui_reset(argv[2]);mods_root=argv[1];mod_was_install();ModPlan *plan=mod_packages_read(argv[1],report);
    ModRuntime *rt=plan?mod_runtime_start(plan,report,NULL):NULL;
    while(mod_runtime_event(rt,NULL)){}
    mod_ui_interaction(1);dump();
    for(int i=3;i<argc;++i) {
        if(!strcmp(argv[i],"--save-fail")){setenv("MOD_SAVE_FAIL","1",1);continue;}
        if(!strcmp(argv[i],"--save-ok")){unsetenv("MOD_SAVE_FAIL");continue;}
        if(!strcmp(argv[i],"--dump")){dump();continue;}
        if(!strcmp(argv[i],"--close")){mod_ui_interaction(0);continue;}
        if(!strcmp(argv[i],"--drain")){while(mod_runtime_actions(rt,NULL)){}continue;}
        if(!strcmp(argv[i],"--shutdown")){mod_ui_shutdown();mod_runtime_stop(rt);rt=NULL;continue;}
        char id[65],field[65];int value;
        int host=!strncmp(argv[i],"--hosts=",8),queue=host||!strncmp(argv[i],"--queue=",8),stale=!strncmp(argv[i],"--stale=",8);
        const char *arg=queue||stale?argv[i]+8:!strncmp(argv[i],"--set=",6)?argv[i]+6:NULL;
        if(!arg || sscanf(arg,"%64[^:]:%64[^:]:%d",id,field,&value)!=3)return 2;
        ModSnapshot *s=malloc(sizeof *s);mod_ui_snapshot(s);ModAction a={0};a.generation=s->generation+stale;a.session=s->session;strcpy(a.mod,id);strcpy(a.field,field);a.value=value;
        for(int j=0;j<s->count;++j)if(!strcmp(id,s->mods[j].id))for(int k=0;k<s->mods[j].field_count;++k)if(!strcmp(field,s->mods[j].fields[k].id))a.type=s->mods[j].fields[k].type;
        free(s);printf("submitted %s %s %d\n",id,field,(host?mod_ui_native_submit:mod_ui_submit)(&a));
        if(!queue)while(mod_runtime_actions(rt,NULL)){}
    }
    dump();mod_ui_shutdown();mod_runtime_stop(rt);mod_packages_free(plan);return 0;
}
