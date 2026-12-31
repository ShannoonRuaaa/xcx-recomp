#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "mod_settings.h"
#include "platform/platform.h"
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
static atomic_flag gate=ATOMIC_FLAG_INIT;
static ModSnapshot snapshot;
static ModAction queue[MOD_UI_MAX*MOD_FIELD_MAX];   // one per field: the host's own always fit
static int queued,active,stopped,started;
static ModIntent intents[MOD_ACTION_MAX];static int intent_count;
static char directory[4096];
static void take(void) { while (atomic_flag_test_and_set_explicit(&gate,memory_order_acquire)) {} }
static void release(void) { atomic_flag_clear_explicit(&gate,memory_order_release); }
void mod_ui_reset(const char *root) {
    take(); uint64_t generation=snapshot.generation+1; memset(&snapshot,0,sizeof snapshot);snapshot.generation=generation;snapshot.session=1;
    started=1;queued=active=stopped=intent_count=0;snprintf(directory,sizeof directory,"%s",root?root:""); release();
}
// The host's value for a field: the page has it, though the mod did not take it yet (with the gate taken).
static void show_native(ModView *v,const ModAction *a) {
    for (int i=0;i<v->field_count;++i) if (!strcmp(a->field,v->fields[i].id)) {v->fields[i].value=a->value;v->persistence_dirty=1;}
}
void mod_ui_publish(const ModView *view) {
    take(); int slot=-1;
    for (int i=0;i<snapshot.count;++i) if (!strcmp(view->id,snapshot.mods[i].id)) slot=i;
    if (slot<0 && snapshot.count<MOD_UI_MAX) slot=snapshot.count++;
    for (int i=0;slot<0 && i<snapshot.count;++i) if (snapshot.mods[i].status==MOD_DISABLED) slot=i;   // full: that of one that is off
    if (slot>=0 && !stopped) {
        snapshot.mods[slot]=*view;++snapshot.changes;
        for (int i=0;i<queued;++i) if (queue[i].native && !strcmp(queue[i].mod,view->id)) show_native(&snapshot.mods[slot],&queue[i]);
    }
    release();
}
void mod_ui_only(int (*known)(void *of,const char *id),void *of) {
    take();
    for (int i=0;i<snapshot.count && !stopped;++i) {
        ModView *v=&snapshot.mods[i];
        if ((v->status==MOD_STARTING || v->status==MOD_INCOMPATIBLE) && !known(of,v->id)) {v->status=MOD_DISABLED;v->at_start=0;v->diagnostic[0]=0;++snapshot.changes;}
    }
    release();
}
// Copies the header and the views in use only: the Mods tab takes a snapshot every frame.
static void copy(ModSnapshot *out,int same) {
    take();
    same=same&&out->changes&&out->changes==snapshot.changes&&out->generation==snapshot.generation&&out->count==snapshot.count;
    memcpy(out,&snapshot,offsetof(ModSnapshot,mods));
    if(!same)memcpy(out->mods,snapshot.mods,(size_t)snapshot.count*sizeof *snapshot.mods);
    out->pending=queued;out->intent_pending=intent_count;release();
}
void mod_ui_snapshot(ModSnapshot *out) { copy(out,0); }
// At 64 views a whole copy is a megabyte: the Mods tab and the catalog take one every frame they are open.
void mod_ui_snapshot_since(ModSnapshot *out) { copy(out,1); }
int mod_ui_loaded(const char *id,const char *page) {
    take();int ok=0;
    for(int i=0;i<snapshot.count&&!ok;++i)ok=!strcmp(id,snapshot.mods[i].id)&&snapshot.mods[i].status==MOD_LOADED&&(!page||!strcmp(page,snapshot.mods[i].page_id));
    release();return ok;
}
int mod_ui_host_started(void) { take();int yes=started;release();return yes; }
int mod_ui_own_page(const char *id) {
    take();int yes=0;
    for(int i=0;i<snapshot.count&&!yes;++i)yes=!strcmp(id,snapshot.mods[i].id)&&snapshot.mods[i].status==MOD_LOADED&&snapshot.mods[i].field_count;
    release();return yes;
}
int mod_ui_status(const char *id) {
    take();int status=0;
    for(int i=0;i<snapshot.count&&!status;++i)if(!strcmp(id,snapshot.mods[i].id))status=snapshot.mods[i].status;
    release();return status;
}
uint64_t mod_ui_changes(void) { take();const uint64_t n=snapshot.changes;release();return n; }
int mod_ui_running(char (*ids)[65],int cap) {
    take();int n=0;
    for(int i=0;i<snapshot.count&&n<cap;++i) {
        const int status=snapshot.mods[i].status;
        if(status==MOD_LOADED||status==MOD_STARTING||status==MOD_FAULTED)memcpy(ids[n++],snapshot.mods[i].id,sizeof ids[0]);
    }
    release();return n;
}
int mod_ui_started(const char *id) {
    int in=0;take();
    for(int i=0;i<snapshot.count&&!in;++i)if(!strcmp(snapshot.mods[i].id,id))in=snapshot.mods[i].status==MOD_LOADED||snapshot.mods[i].status==MOD_FAULTED;
    release();return in;
}
void mod_ui_interaction(int enabled) {
    take();
    if (active!=enabled) {
        active=enabled;++snapshot.session;
        if (!active) {
            int kept=0;
            for (int i=0;i<queued;++i) if (queue[i].native) queue[kept++]=queue[i];
            queued=kept;intent_count=0;
        }
    }
    release();
}
static int submit(const ModAction *a,int native) {
    int ok=0,m=-1,f=-1;take();
    if (!memchr(a->mod,0,sizeof a->mod) || !memchr(a->field,0,sizeof a->field)) goto done;
    if (stopped || a->generation!=snapshot.generation || (!native && (!active || a->session!=snapshot.session))) goto done;
    for (int i=0;i<snapshot.count;++i) if (!strcmp(a->mod,snapshot.mods[i].id)) m=i;
    if (m<0 || snapshot.mods[m].status!=MOD_LOADED) goto done;
    for (int i=0;i<snapshot.mods[m].field_count;++i) if (!strcmp(a->field,snapshot.mods[m].fields[i].id)) f=i;
    if (f<0) goto done;
    ModField *field=&snapshot.mods[m].fields[f];
    if (a->type!=field->type || a->value<field->minimum || a->value>field->maximum) goto done;
    for (int i=0;i<queued;++i) if (!strcmp(a->mod,queue[i].mod) && !strcmp(a->field,queue[i].field)) {native|=queue[i].native;queue[i]=*a;queue[i].native=native;ok=1;goto done;}
    if (native || queued<MOD_ACTION_MAX) {queue[queued]=*a;queue[queued++].native=native;ok=1;snapshot.notice[0]=0;}
    else snprintf(snapshot.notice,sizeof snapshot.notice,"Settings queue is full; try again.");
 done:
    if (ok && native) {show_native(&snapshot.mods[m],a);++snapshot.changes;}
    release();return ok;
}
int mod_ui_submit(const ModAction *a) {return submit(a,0);}
int mod_ui_native_submit(const ModAction *a) {return submit(a,1);}
int mod_ui_action_current(const ModAction *a) {take();int ok=!stopped&&a->generation==snapshot.generation&&(a->native||(active&&a->session==snapshot.session));release();return ok;}
int mod_ui_pop(ModAction *out) { take();int ok=queued>0&&!stopped;if(ok) {*out=queue[0];memmove(queue,queue+1,(size_t)(--queued)*sizeof *queue);} release();return ok; }
void mod_ui_shutdown(void) { take();stopped=1;active=0;queued=intent_count=0;++snapshot.session;release(); }
void mod_ui_start_failed(const char *reason) {
    take();
    if(!stopped)for(int i=0;i<snapshot.count;++i)if(snapshot.mods[i].status==MOD_STARTING) {
        snapshot.mods[i].status=MOD_FAULTED;++snapshot.changes;   // mod_ui_snapshot_since copies again
        snprintf(snapshot.mods[i].diagnostic,sizeof snapshot.mods[i].diagnostic,"%s",reason);
    }
    release();
}
void mod_settings_directory(const char *dir) {take();if(!directory[0]&&dir)snprintf(directory,sizeof directory,"%s",dir);release();}

// A mod's settings file (copy 0), or one of the copies kept beside it: <id>.ini.bak, <id>.ini.bak2 ... <id>.ini.bak9.
#define COPIES 9
// The id may come from a profile's file: never a path out of the folder.
static int setting_name(const char *id,int copy,char *out,size_t size) {
    if(!id[0]||strpbrk(id,"/\\:"))return 0;
    if(copy>1)return snprintf(out,size,"%s.ini.bak%d",id,copy)<(int)size;
    return snprintf(out,size,"%s.ini%s",id,copy?".bak":"")<(int)size;
}
static int setting_path(const char *id,int copy,char *out,size_t size) {
    char name[80];
    if (!directory[0] || !setting_name(id,copy,name,sizeof name)) return 0;
    return snprintf(out,size,"%s/%s",directory,name)<(int)size;
}
static int stored_value(const ModField *f,const char *text,int *value) {
    if (f->type==MOD_ENUM) {
        if (strncmp(text,"e:",2)) return 0;
        for (int i=0;i<f->option_count;++i) if (!strcmp(text+2,f->options[i].id)) {*value=i;return 1;}
        return 0;
    }
    if (strlen(text)<2) return 0;
    if (text[0]!=(f->type==MOD_BOOL?'b':'i') || text[1]!=':') return 0;
    errno=0;char *end;long n=strtol(text+2,&end,10);
    if (errno || end==text+2 || *end || n<f->minimum || n>f->maximum) return 0;
    *value=(int)n;return 1;
}
// Settings use their own bounded snapshot reader; game-save helpers are unchanged.
// Return 0 only for an absent file/root, 1 for a complete regular file of cap bytes at most, SETTINGS_ELSEWHERE
// when the settings folder is a link or no folder (nothing is read or written there), -1 otherwise.
#define SETTINGS_ELSEWHERE (-2)
static int settings_read(const char *id,int copy,char *data,size_t cap,size_t *length) {
#ifdef _WIN32
    char path[4096];wchar_t root[4096],wide[4096];
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,directory,-1,root,4096))return -1;
    HANDLE dir=CreateFileW(root,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,NULL);
    if(dir==INVALID_HANDLE_VALUE){DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:-1;}
    BY_HANDLE_FILE_INFORMATION info;
    int valid=GetFileType(dir)==FILE_TYPE_DISK && GetFileInformationByHandle(dir,&info) && (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
    CloseHandle(dir);if(!valid)return SETTINGS_ELSEWHERE;
    if(!setting_path(id,copy,path,sizeof path) || !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,4096))return -1;
    DWORD attrs=GetFileAttributesW(wide);
    if(attrs==INVALID_FILE_ATTRIBUTES){DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:-1;}
    if(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))return -1;
    HANDLE file=CreateFileW(wide,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,NULL);
    if(file==INVALID_HANDLE_VALUE){DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:-1;}
    LARGE_INTEGER size;int result=-1;
    if(GetFileType(file)==FILE_TYPE_DISK && GetFileInformationByHandle(file,&info) && !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) && GetFileSizeEx(file,&size) && size.QuadPart>=0 && (uint64_t)size.QuadPart<=cap) {
        DWORD got=0,tail=0;char extra;
        if(ReadFile(file,data,(DWORD)size.QuadPart,&got,NULL) && got==(DWORD)size.QuadPart && ReadFile(file,&extra,1,&tail,NULL) && !tail){*length=got;result=1;}
    }
    CloseHandle(file);return result;
#else
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(dir<0)return errno==ENOENT?0:errno==ELOOP||errno==ENOTDIR?SETTINGS_ELSEWHERE:-1;
    char name[80];struct stat st;
    if(!setting_name(id,copy,name,sizeof name)){close(dir);return -1;}
    // Reject special files before open as well as checking the actual opened handle.
    if(fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)) {int e=errno;close(dir);return e==ENOENT?0:-1;}
    if(!S_ISREG(st.st_mode)){close(dir);return -1;}
    int file=openat(dir,name,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);close(dir);
    if(file<0)return -1;
    int result=-1;
    if(!fstat(file,&st) && S_ISREG(st.st_mode) && st.st_size>=0 && (uint64_t)st.st_size<=cap) {
        size_t at=0,n=(size_t)st.st_size;
        while(at<n) {ssize_t got=read(file,data+at,n-at);if(got<0 && errno==EINTR)continue;if(got<=0)break;at+=(size_t)got;}
        char extra;ssize_t tail;
        do {tail=read(file,&extra,1);}while(tail<0 && errno==EINTR);
        if(at==n && tail==0){*length=n;result=1;}
    }
    close(file);return result;
#endif
}
// The line under a page about its stored settings (save_note), in the menu language when mod_settings_texts gave a source.
static const char *(*note_text)(int note);
void mod_settings_texts(const char *(*text)(int note)) {note_text=text;}
static const char *const english[MOD_NOTE_COUNT]={
    [MOD_NOTE_SAVED]="Saved",
    [MOD_NOTE_SAVED_COPY]="Saved. The settings file as it was is kept as %s.",
    [MOD_NOTE_FAILED]="Save failed; previous file preserved. Session value retained.",
    [MOD_NOTE_NO_PLACE]="Persistence unavailable; session values only.",
    [MOD_NOTE_UNFIT]="Stored values that no longer fit: %d, back at the default. The others are kept.",
    [MOD_NOTE_UNREADABLE]="Stored settings unreadable or unsafe; using defaults.",
    [MOD_NOTE_REJECTED]="Stored settings rejected; using defaults.",
};
static const char *note_format(int note) {
    const char *t=note_text?note_text(note):NULL;
    return t&&*t?t:english[note];
}
static void set_note(ModView *v,int note,int count,const char *file) {
    v->note_kind=note;v->note_count=count;
    if(note==MOD_NOTE_UNFIT)snprintf(v->save_note,sizeof v->save_note,note_format(note),count);
    else if(note==MOD_NOTE_SAVED_COPY)snprintf(v->save_note,sizeof v->save_note,note_format(note),file);
    else snprintf(v->save_note,sizeof v->save_note,"%s",note_format(note));
}
void mod_settings_load_line(const ModView *v,char *out,size_t cap) {
    if(v->note_kind==MOD_NOTE_UNFIT)snprintf(out,cap,english[MOD_NOTE_UNFIT],v->note_count);
    else snprintf(out,cap,"%s",v->note_kind==MOD_NOTE_UNREADABLE||v->note_kind==MOD_NOTE_REJECTED?english[v->note_kind]:"");
}

#define SETTINGS_BYTES MOD_SETTINGS_BYTES   // the most a settings file has: a longer one is not read
#define SETTINGS_LINE 72      // a value in it: "e:" and an id of 64, its NUL
// One writer at a time: a page's save (the Lua thread's too) and mod_settings_put read a file and write it again.
// The system's own lock and not a PlatMutex: the mod tests build this file without platform/.
#ifdef _WIN32
static SRWLOCK files=SRWLOCK_INIT;
static void files_take(void) {AcquireSRWLockExclusive(&files);}
static void files_release(void) {ReleaseSRWLockExclusive(&files);}
#else
static pthread_mutex_t files=PTHREAD_MUTEX_INITIALIZER;
static void files_take(void) {pthread_mutex_lock(&files);}
static void files_release(void) {pthread_mutex_unlock(&files);}
#endif
// The settings' old names (runtime/mod_was.h), when mod_settings_names gave a reader.
static const ModSettingsNames *old_names;
void mod_settings_names(const ModSettingsNames *names) {old_names=names;}
static ModWas *names_open(const ModView *page,int quiet) {return old_names?old_names->open(page,quiet):NULL;}
static void names_close(ModWas *was) {if(was)old_names->close(was);}
_Static_assert(MOD_FIELD_MAX<=32,"Stored.fit has one bit for each field");
typedef struct {
    int whole;                  // the file as a whole is none this build understands: no value of it is used
    int unfit;                  // fields whose stored value the page no longer allows, or that are stored twice
    int lost;                   // a save would lose something: the whole file, or a line that is no "key=value"
    unsigned lost_fields;       // or the stored value of these fields, one bit each: unfit, or there twice
    unsigned fit;               // the fields with a stored value that fits, one bit each
    int value[MOD_FIELD_MAX];   // theirs
    size_t kept;                // bytes of the lines of keys this page doesn't have, moved to the start of the text
} Stored;
// Nothing in the file, as a power cut may leave one: nothing to lose.
static int blank(const char *text,size_t n) {
    size_t i=0;
    while(i<n&&(!text[i]||strchr(" \t\r\n",text[i])))++i;
    return i==n;
}
// A settings file's text (n bytes and a NUL, cut up here) against the page. Each value stands for itself: one the page
// doesn't allow says nothing about the others. A key the page doesn't have belongs to another version of the mod, so a
// save keeps its line; when it is an old name of a field without a line of its own, the field takes its value. A save gives
// no names: it asks only what it would lose, and a field's own line that fits only through them is one it rewrites.
static Stored stored_read(const ModView *page,const ModWas *was,char *text,size_t n) {
    Stored s={0};unsigned seen=0;
    if(blank(text,n)){s.whole=1;return s;}
    if(memchr(text,0,n)){s.whole=s.lost=1;return s;}
    int first=1;
    for(char *line=text;line;) {
        char *next=strchr(line,'\n');if(next)*next++=0;
        size_t len=strlen(line);if(len&&line[len-1]=='\r')line[--len]=0;
        if(first) {
            if(strcmp(line,"version=1")){s.whole=s.lost=1;return s;}
            first=0;
        } else if(len) {
            char *value=strchr(line,'=');int field=-1;
            if(!value||value==line)s.lost=1;
            else {
                *value=0;
                for(int i=0;i<page->field_count;++i)if(!strcmp(line,page->fields[i].id))field=i;
                *value++='=';
                if(field<0){memmove(text+s.kept,line,len);text[s.kept+len]='\n';s.kept+=len+1;}   // never past this line's own place
                else {
                    const unsigned bit=1u<<field;
                    int ok=!(seen&bit)&&stored_value(&page->fields[field],value,&s.value[field]);
                    if(!ok&&!(seen&bit)&&was)old_names->value(was,page,field,page->fields[field].id,value,&s.value[field],&ok);
                    if(ok)s.fit|=bit;
                    else {if(!(seen&bit)||(s.fit&bit))++s.unfit;s.fit&=~bit;s.lost_fields|=bit;}
                    seen|=bit;
                }
            }
        }
        line=next;
    }
    int age[MOD_FIELD_MAX]={0},fits[MOD_FIELD_MAX]={0};
    for(char *line=text;was&&line<text+s.kept;) {
        char *end=memchr(line,'\n',(size_t)(text+s.kept-line)),*eq=memchr(line,'=',(size_t)(end-line));
        *end=*eq=0;
        for(int i=0;i<page->field_count;++i) {
            int value=0,fit=0;
            const int a=seen&(1u<<i)?0:old_names->value(was,page,i,line,eq+1,&value,&fit);
            if(a&&(!age[i]||a<age[i])){age[i]=a;fits[i]=fit;s.value[i]=value;}
        }
        *end='\n';*eq='=';
        line=end+1;
    }
    for(int i=0;i<page->field_count;++i) {
        if(fits[i])s.fit|=1u<<i;
        else if(age[i])++s.unfit;   // its line stays in the file: nothing is lost
    }
    return s;
}
void mod_settings_today(const ModView *page,const ModStoredValue *values,int count,void (*each)(void *ctx,const char *key,const char *value),void *ctx) {
    unsigned own=0;int fit=1;
    for(int i=0;i<count;++i) {
        int field=-1,value;
        for(int f=0;f<page->field_count;++f)if(!strcmp(values[i].key,page->fields[f].id))field=f;
        if(field>=0)own|=1u<<field;
        fit&=field>=0&&stored_value(&page->fields[field],values[i].value,&value);
    }
    ModWas *was=fit?NULL:names_open(page,1);   // reads the mod's file: only when a value has no place
    int from[MOD_FIELD_MAX],age[MOD_FIELD_MAX]={0},to[MOD_FIELD_MAX]={0};   // the value a field takes, and what it is there
    for(int f=0;f<MOD_FIELD_MAX;++f)from[f]=-1;
    unsigned fits=0;
    for(int i=0;was&&i<count;++i)for(int f=0;f<page->field_count;++f) {
        int value=0,ok=0;
        const int a=old_names->value(was,page,f,values[i].key,values[i].value,&value,&ok);
        const int today=!strcmp(values[i].key,page->fields[f].id);
        if(!a||((own&(1u<<f))&&!today)||(age[f]&&a>=age[f]))continue;
        age[f]=a;from[f]=i;to[f]=value;fits=ok?fits|1u<<f:fits&~(1u<<f);
    }
    for(int i=0;i<count;++i) {
        int taken=0,wanted=0,today=0;   // a field takes it; one would, but it doesn't fit there; it has today's name
        for(int f=0;f<page->field_count;++f) {
            today|=!strcmp(values[i].key,page->fields[f].id);
            if(from[f]!=i)continue;
            wanted=1;
            if(!(fits&(1u<<f)))continue;
            const ModField *x=&page->fields[f];
            char text[SETTINGS_LINE];
            if(x->type==MOD_ENUM)snprintf(text,sizeof text,"e:%s",x->options[to[f]].id);
            else snprintf(text,sizeof text,"%c:%d",x->type==MOD_BOOL?'b':'i',to[f]);
            each(ctx,x->id,text);taken=1;
        }
        if(!taken&&(wanted||today||!was||!old_names->named(was,values[i].key)))each(ctx,values[i].key,values[i].value);
    }
    names_close(was);
}
// "version=1" and the page's values, but the lines in held for the fields of the mask. The length.
static size_t page_text(const ModView *view,unsigned mask,char held[][SETTINGS_LINE],char *out,size_t cap) {
    size_t at=(size_t)snprintf(out,cap,"version=1\n");
    for(int i=0;i<view->field_count;++i) {
        const ModField *f=&view->fields[i];
        if(mask&(1u<<i))at+=(size_t)snprintf(out+at,cap-at,"%s=%s\n",f->id,held[i]);
        else if(f->type==MOD_ENUM)at+=(size_t)snprintf(out+at,cap-at,"%s=e:%s\n",f->id,f->options[f->value].id);
        else at+=(size_t)snprintf(out+at,cap-at,"%s=%c:%d\n",f->id,f->type==MOD_BOOL?'b':'i',f->value);
    }
    return at;
}

// Values mod_settings_put wrote for a page that isn't there yet, by mod, until a page reads them. The mod may be running
// with its page as it was: a save of that page leaves such a value alone, until the player changes that setting there.
typedef struct Waiting {
    struct Waiting *next;
    char id[65];
    char had[SETTINGS_BYTES+1];size_t had_n;   // the file as the running page read or last saved it: what its fields had
    char (*keys)[65];int count;
} Waiting;
static Waiting *waiting;   // with files taken
static Waiting *waiting_of(const char *id) {
    Waiting *w=waiting;
    while(w&&strcmp(w->id,id))w=w->next;
    return w;
}
static int waits(const Waiting *w,const char *key) {
    for(int i=0;w&&i<w->count;++i)if(!strcmp(w->keys[i],key))return i+1;
    return 0;
}
static void waiting_drop(Waiting *w,const char *key) {
    const int i=waits(w,key);
    if(i)memmove(w->keys[i-1],w->keys[i],(size_t)(--w->count-(i-1))*sizeof *w->keys);
}
static void waiting_free(Waiting *w) {
    for(Waiting **p=&waiting;w&&*p;p=&(*p)->next)if(*p==w){*p=w->next;free(w->keys);free(w);return;}
}
static void load_page(ModView *view) {
    char data[SETTINGS_BYTES+1];
    size_t n=0;int result=settings_read(view->id,0,data,SETTINGS_BYTES,&n);
    view->stored_unread=0;
    if(!result)return;
    if(result<0){view->stored_unread=1;set_note(view,MOD_NOTE_UNREADABLE,0,NULL);return;}
    data[n]=0;
    ModWas *was=names_open(view,0);
    const Stored s=stored_read(view,was,data,n);
    names_close(was);
    if(s.whole){set_note(view,MOD_NOTE_REJECTED,0,NULL);return;}
    for(int i=0;i<view->field_count;++i)if(s.fit&(1u<<i))view->fields[i].value=s.value[i];
    if(s.unfit)set_note(view,MOD_NOTE_UNFIT,s.unfit,NULL);
    Waiting *w=waiting_of(view->id);
    if(w) {
        for(int i=0;i<view->field_count;++i)if(s.fit&(1u<<i))waiting_drop(w,view->fields[i].id);
        w->had_n=page_text(view,0,NULL,w->had,sizeof w->had);
        if(!w->count)waiting_free(w);
    }
}
void mod_settings_load(ModView *view) {
    if(!directory[0])return;
    files_take();
    load_page(view);
    files_release();
}
// The value of key's first line in a file's text (n bytes and a NUL) into out: 0 when it has none that fits there.
static int line_value(const char *text,const char *key,char *out,size_t cap) {
    const size_t k=strlen(key);
    for(const char *line=strchr(text,'\n');line;line=strchr(line,'\n')) {   // past the version line
        ++line;
        if(strncmp(line,key,k)||line[k]!='=')continue;
        const size_t len=strcspn(line+k+1,"\r\n");
        if(len>=cap)return 0;
        memcpy(out,line+k+1,len);out[len]=0;return 1;
    }
    return 0;
}
// Appends the kept lines, whole ones only, up to SETTINGS_BYTES: when not all have room, the values that wait for another
// page come first, then the settings' old names, which the version before needs. 0 when some were left out.
static int keep_lines(const ModView *page,char *data,size_t *at,char *kept,size_t n,const Waiting *w) {
    if(*at+n<=SETTINGS_BYTES){memcpy(data+*at,kept,n);*at+=n;return 1;}
    ModWas *was=names_open(page,1);
    for(int pass=0;pass<3;++pass) {
        for(char *line=kept;line<kept+n;) {
            char *end=memchr(line,'\n',(size_t)(kept+n-line)),*eq=memchr(line,'=',(size_t)(end-line));
            const size_t len=(size_t)(end+1-line);
            *eq=0;
            const int turn=waits(w,line)?0:was&&old_names->named(was,line)?1:2;
            *eq='=';
            if(turn==pass) {
                if(*at+len>SETTINGS_BYTES)break;
                memcpy(data+*at,line,len);*at+=len;
            }
            line=end+1;
        }
    }
    names_close(was);
    return 0;
}
// Keeps the file as it is under the first free name of its copies; with none free the last copy is replaced, so the oldest
// ones stay. move: a file that is no settings file to read is renamed and not copied. A copy with the same bytes serves as
// well (files up to COMPARE_BYTES are compared). Which copy has the file now, 0 when none does.
#define COMPARE_BYTES (1024*1024)
static int keep_file(const char *id,int move) {
    char from[4096],to[4096];
    const size_t cap=move?COMPARE_BYTES:SETTINGS_BYTES;
    size_t n=0,m=0;
    char *text=malloc(2*cap),*other=text?text+cap:NULL;
    const int known=text&&settings_read(id,0,text,cap,&n)>0;
    int slot=0,same=0;
    for(int i=1;i<=COPIES&&!same&&setting_path(id,i,to,sizeof to);++i) {
        const int kind=plat_fs_kind(to);
        if(kind==PLAT_FS_MISSING){if(!slot)slot=i;}
        else if(known&&kind==PLAT_FS_FILE&&settings_read(id,i,other,cap,&m)>0&&m==n&&!memcmp(text,other,n))same=i;
    }
    if(!slot)slot=COPIES;
    int kept=same;
    if(!same&&setting_path(id,0,from,sizeof from)&&setting_path(id,slot,to,sizeof to)&&
       (move?plat_fs_replace(from,to)==PLAT_FS_OK:known&&plat_file_write_atomic(to,text,n)))kept=slot;
    free(text);
    return kept;
}
// Saves the page's values and the lines of the keys it doesn't have. When that loses something of the file as it is, the
// file is kept as a copy first. No copy, no save.
static int save_page(ModView *view) {
    char path[4096],old[SETTINGS_BYTES+1],data[SETTINGS_BYTES+1],held[MOD_FIELD_MAX][SETTINGS_LINE],name[80]="";
    if(!setting_path(view->id,0,path,sizeof path)) {set_note(view,MOD_NOTE_NO_PLACE,0,NULL);view->persistence_dirty=1;return 0;}
    plat_file_mkdir_p(directory);
    size_t n=0;
    const int result=settings_read(view->id,0,old,SETTINGS_BYTES,&n);
    if(result==SETTINGS_ELSEWHERE) {set_note(view,MOD_NOTE_NO_PLACE,0,NULL);view->persistence_dirty=1;return 0;}
    int ok=1,copy=0,lost=result<0;
    unsigned hold=0;
    Waiting *w=waiting_of(view->id);
    if(result>0)old[n]=0;
    if(w&&result>0) {   // the settings that wait and that the player left alone since
        memcpy(data,w->had,w->had_n);data[w->had_n]=0;
        ModWas *was=names_open(view,1);
        const Stored had=stored_read(view,was,data,w->had_n);
        names_close(was);
        for(int i=0;i<view->field_count;++i) {
            const ModField *f=&view->fields[i];
            if(waits(w,f->id)&&f->value==(had.fit&(1u<<i)?had.value[i]:f->default_value)&&line_value(old,f->id,held[i],SETTINGS_LINE))hold|=1u<<i;
        }
    }
    size_t at=page_text(view,hold,held,data,sizeof data);
    if(result>0) {
        const Stored s=stored_read(view,NULL,old,n);
        lost=s.lost||(s.lost_fields&~hold)||(!s.whole&&view->stored_unread);   // unread: read now, not at the start: its values are none of this page's
        if(!keep_lines(view,data,&at,old,s.whole?0:s.kept,w))lost=1;
    }
    if(lost)ok=(copy=keep_file(view->id,result<0))>0;
    if(copy)setting_name(view->id,copy,name,sizeof name);
    ok=ok&&plat_file_write_atomic(path,data,at);
    if(!ok&&copy&&result<0&&setting_path(view->id,copy,old,sizeof old))plat_fs_rename(old,path,1);   // back in its place
    if(ok&&w) {
        for(int i=0;i<view->field_count;++i)if(!(hold&(1u<<i)))waiting_drop(w,view->fields[i].id);
        w->had_n=page_text(view,0,NULL,w->had,sizeof w->had);
        if(!w->count)waiting_free(w);
    }
    view->persistence_dirty=!ok;
    if(ok)view->stored_unread=0;
    set_note(view,!ok?MOD_NOTE_FAILED:copy?MOD_NOTE_SAVED_COPY:MOD_NOTE_SAVED,0,name);
    return ok;
}
static void (*on_save)(const char *id,const ModView *page);
void mod_settings_on_save(void (*fn)(const char *id,const ModView *page)) {on_save=fn;}
static void saved(const char *id,const ModView *page) {if(on_save)on_save(id,page);}
int mod_settings_save(ModView *view) {
    files_take();
    const int ok=save_page(view);
    files_release();if(ok)saved(view->id,view);
    return ok;
}

// The next "key=value" line of a file's text (cut up), NULL at its end. Lines that are none are passed over.
static char *next_value(char **at,char **value) {
    while(*at) {
        char *line=*at,*end=strchr(line,'\n');
        if(end)*end++=0;
        *at=end;
        size_t n=strlen(line);if(n&&line[n-1]=='\r')line[--n]=0;
        char *eq=strchr(line,'=');
        if(eq&&eq!=line){*eq=0;*value=eq+1;return line;}
    }
    return NULL;
}
// Past the version line of a file this build understands, else NULL.
static char *values_of(char *text,size_t n) {
    text[n]=0;
    if(memchr(text,0,n)||strncmp(text,"version=1",9))return NULL;
    char *at=text+9;
    if(*at=='\r')++at;
    return *at=='\n'?at+1:*at?NULL:at;
}
int mod_settings_stored(const char *id,void (*each)(void *ctx,const char *key,const char *value),void *ctx) {
    char text[SETTINGS_BYTES+1],*value;size_t n=0;
    if(!directory[0])return 0;
    const int result=settings_read(id,0,text,SETTINGS_BYTES,&n);
    if(result<=0)return result?-1:0;
    char *at=values_of(text,n);
    if(!at)return -1;
    for(char *key;(key=next_value(&at,&value));)each(ctx,key,value);
    return 1;
}
static int storable(const char *key,const char *value) {
    if(!key[0]||strlen(key)>64||strchr(key,'=')||!value[0]||!strchr("bie",value[0])||value[1]!=':')return 0;
    for(const char *c=key;*c;++c)if((unsigned char)*c<=' ')return 0;
    for(const char *c=value;*c;++c)if((unsigned char)*c<' ')return 0;
    return 1;
}
static int replace_file(const char *id,const ModStoredValue *values,int count) {
    char path[4096],old[SETTINGS_BYTES+1],data[SETTINGS_BYTES+1],*value;
    if(!setting_path(id,0,path,sizeof path))return -1;
    size_t at=(size_t)snprintf(data,sizeof data,"version=1\n"),n=0;int refused=0;
    for(int i=0;i<count;++i) {
        if(!storable(values[i].key,values[i].value)){++refused;continue;}
        const size_t more=(size_t)snprintf(data+at,sizeof data-at,"%s=%s\n",values[i].key,values[i].value);
        if(more>=sizeof data-at)return -1;
        at+=more;
    }
    plat_file_mkdir_p(directory);
    const int result=settings_read(id,0,old,SETTINGS_BYTES,&n);
    if(result<0)return -1;
    if(result) {
        char *line=values_of(old,n);int lost=!line&&n;
        for(char *key;line&&!lost&&(key=next_value(&line,&value));) {
            int listed=0;
            for(int i=0;i<count&&!listed;++i)listed=!strcmp(key,values[i].key)&&storable(key,values[i].value);
            lost=!listed;
        }
        if(lost&&!keep_file(id,0))return -1;
    }
    if(!plat_file_write_atomic(path,data,at))return -1;
    waiting_free(waiting_of(id));
    return refused;
}
int mod_settings_replace(const char *id,const ModStoredValue *values,int count) {
    files_take();
    const int refused=replace_file(id,values,count);
    files_release();if(refused>=0)saved(id,NULL);
    return refused;
}
static int puttable(const ModStoredValue *v) {return storable(v->key,v->value)&&strlen(v->value)<SETTINGS_LINE;}
// Whether a list has a puttable value for the key; from: its entries from there on only.
static int listed(const ModStoredValue *values,int from,int count,const char *key,size_t n) {
    for(int i=from;i<count;++i)if(strlen(values[i].key)==n&&!memcmp(values[i].key,key,n)&&puttable(&values[i]))return 1;
    return 0;
}
static int put_file(const char *id,const ModStoredValue *values,int count) {
    char path[4096],old[SETTINGS_BYTES+1],data[SETTINGS_BYTES+1],check[SETTINGS_BYTES+1];
    if(strlen(id)>64||!setting_path(id,0,path,sizeof path))return -1;
    size_t at=(size_t)snprintf(data,sizeof data,"version=1\n"),n=0;int refused=0,lost=0;
    for(int i=0;i<count;++i) {
        if(!puttable(&values[i])){++refused;continue;}
        if(listed(values,i+1,count,values[i].key,strlen(values[i].key)))continue;   // the last one counts
        const size_t more=(size_t)snprintf(data+at,sizeof data-at,"%s=%s\n",values[i].key,values[i].value);
        if(more>=sizeof data-at)return -1;
        at+=more;
    }
    if(refused==count)return refused;
    plat_file_mkdir_p(directory);
    const int result=settings_read(id,0,old,SETTINGS_BYTES,&n);
    if(result<0)return -1;
    if(blank(old,n))n=0;
    old[n]=0;
    if(n) {
        memcpy(check,old,n);
        const char *line=values_of(check,n);
        lost=!line;
        for(line=line?old+(line-check):NULL;line&&*line;) {   // the other lines, as they are
            const size_t len=strcspn(line,"\n"),bare=len&&line[len-1]=='\r'?len-1:len,key=strcspn(line,"=\n");
            if(bare&&!(key<len&&listed(values,0,count,line,key))) {
                if(at+bare+1>SETTINGS_BYTES)lost=1;
                else {memcpy(data+at,line,bare);at+=bare;data[at++]='\n';}
            }
            line+=len+(line[len]=='\n');
        }
    }
    Waiting *w=waiting_of(id);
    if(!w) {
        if(!(w=calloc(1,sizeof *w)))return -1;
        strcpy(w->id,id);memcpy(w->had,old,n);w->had_n=n;w->next=waiting;waiting=w;
    }
    char (*keys)[65]=realloc(w->keys,(size_t)(w->count+count)*sizeof *keys);
    if(keys)w->keys=keys;
    if(!keys||(lost&&!keep_file(id,0))||!plat_file_write_atomic(path,data,at)) {
        if(!w->count)waiting_free(w);
        return -1;
    }
    for(int i=0;i<count;++i)if(puttable(&values[i])&&!waits(w,values[i].key))strcpy(w->keys[w->count++],values[i].key);
    return refused;
}
int mod_settings_put(const char *id,const ModStoredValue *values,int count) {
    files_take();
    const int refused=count>0?put_file(id,values,count):0;
    files_release();if(refused>=0&&refused<count)saved(id,NULL);   // else nothing was written
    return refused;
}

int mod_settings_file_read(const char *id,char text[MOD_SETTINGS_BYTES+1],size_t *n) {
    char path[4096];
    *n=0;text[0]=0;
    if(!directory[0]||strlen(id)>64||!setting_path(id,0,path,sizeof path))return -2;
    files_take();
    const int result=settings_read(id,0,text,SETTINGS_BYTES,n);
    files_release();
    if(result>0)text[*n]=0;
    return result<0?-1:result;
}
int mod_settings_file_restore(const char *id,const char *text,size_t n) {
    char path[4096],now[SETTINGS_BYTES+1];size_t have=0;
    if(!directory[0]||strlen(id)>64||n>SETTINGS_BYTES||!setting_path(id,0,path,sizeof path))return 0;
    files_take();
    const int there=settings_read(id,0,now,SETTINGS_BYTES,&have);
    int ok=text?there==1&&have==n&&!memcmp(now,text,n):!there;
    const int write=!ok&&there>=0;
    if(write) {
        if(text)plat_file_mkdir_p(directory),ok=plat_file_write_atomic(path,text,n);
        else plat_file_delete(path),ok=!plat_file_exists(path);
        if(ok)waiting_free(waiting_of(id));
    }
    files_release();if(ok&&write)saved(id,NULL);
    return ok;
}
void mod_settings_page_from(ModView *page,const char *bytes) {
    char text[SETTINGS_BYTES+1];
    for(int i=0;i<page->field_count;++i)page->fields[i].value=page->fields[i].default_value;
    const size_t n=bytes?strlen(bytes):0;
    if(!n||n>SETTINGS_BYTES)return;
    memcpy(text,bytes,n+1);
    ModWas *was=names_open(page,1);
    const Stored s=stored_read(page,was,text,n);
    names_close(was);
    for(int i=0;!s.whole&&i<page->field_count;++i)if(s.fit&(1u<<i))page->fields[i].value=s.value[i];
}
int mod_settings_values_in(const char *bytes,void (*each)(void *ctx,const char *key,const char *value),void *ctx) {
    char text[SETTINGS_BYTES+1],*value;
    const size_t n=strlen(bytes);
    if(n>SETTINGS_BYTES)return -1;
    memcpy(text,bytes,n);
    char *at=values_of(text,n);
    if(!at)return -1;
    for(char *key;(key=next_value(&at,&value));)each(ctx,key,value);
    return 1;
}

// Shared by the overlay and native paths. The overlay path needs the Mods overlay active and its session; a native
// request (a registered native screen confirming an option) needs neither, but names the same enabled button.
static int intent_submit(const ModIntent *a,int native) {
    int ok=0;take();
    if(!memchr(a->mod,0,sizeof a->mod)||!memchr(a->action,0,sizeof a->action)||stopped||a->generation!=snapshot.generation)goto done;
    if(!native&&(!active||a->session!=snapshot.session))goto done;
    for(int i=0;i<snapshot.count;++i){ModView *m=&snapshot.mods[i];if(strcmp(m->id,a->mod)||m->status!=MOD_LOADED)continue;
        for(int j=0;j<m->button_count;++j){ModButton *b=&m->buttons[j];if(strcmp(b->id,a->action)||!b->enabled||(b->provider&&(!m->provider_available||m->provider_pending)))continue;
            if(intent_count<MOD_ACTION_MAX){intents[intent_count]=*a;intents[intent_count++].native=native;ok=1;if(!native)snapshot.notice[0]=0;}
            else if(!native)snprintf(snapshot.notice,sizeof snapshot.notice,"Action queue is full; try again.");
        }
    }
 done:release();return ok;
}
int mod_ui_intent_submit(const ModIntent *a) {return intent_submit(a,0);}
int mod_ui_native_intent_submit(const char *mod,const char *action,unsigned wait,const char *text) {
    ModIntent a={0};
    if(!mod||!action||strlen(mod)>=sizeof a.mod||strlen(action)>=sizeof a.action||(text&&strlen(text)>=sizeof a.text))return 0;
    take();a.generation=snapshot.generation;release();
    strcpy(a.mod,mod);strcpy(a.action,action);a.wait=wait;if(text)strcpy(a.text,text);return intent_submit(&a,1);
}
int mod_ui_intent_pop(ModIntent *a){take();int ok=intent_count>0&&!stopped;if(ok){*a=intents[0];memmove(intents,intents+1,(size_t)(--intent_count)*sizeof *intents);}release();return ok;}
int mod_ui_intent_current(const ModIntent *a){take();int ok=!stopped&&a->generation==snapshot.generation&&(a->native||(active&&a->session==snapshot.session));release();return ok;}
