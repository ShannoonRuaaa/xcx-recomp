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
static ModAction queue[MOD_ACTION_MAX];
static int queued,active,stopped;
static ModIntent intents[MOD_ACTION_MAX];static int intent_count;
static char directory[4096];
static void take(void) { while (atomic_flag_test_and_set_explicit(&gate,memory_order_acquire)) {} }
static void release(void) { atomic_flag_clear_explicit(&gate,memory_order_release); }
void mod_ui_reset(const char *root) {
    take(); uint64_t generation=snapshot.generation+1; memset(&snapshot,0,sizeof snapshot);snapshot.generation=generation;snapshot.session=1;
    queued=active=stopped=intent_count=0;snprintf(directory,sizeof directory,"%s",root?root:""); release();
}
void mod_ui_publish(const ModView *view) {
    take(); int slot=-1;
    for (int i=0;i<snapshot.count;++i) if (!strcmp(view->id,snapshot.mods[i].id)) slot=i;
    if (slot<0 && snapshot.count<MOD_UI_MAX) slot=snapshot.count++;
    for (int i=0;slot<0 && i<snapshot.count;++i) if (snapshot.mods[i].status==MOD_DISABLED) slot=i;   // full: that of one that is off
    if (slot>=0 && !stopped) {snapshot.mods[slot]=*view;++snapshot.changes;}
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
uint64_t mod_ui_changes(void) { take();const uint64_t n=snapshot.changes;release();return n; }
int mod_ui_running(char (*ids)[65],int cap) {
    take();int n=0;
    for(int i=0;i<snapshot.count&&n<cap;++i) {
        const int status=snapshot.mods[i].status;
        if(status==MOD_LOADED||status==MOD_STARTING||status==MOD_FAULTED)memcpy(ids[n++],snapshot.mods[i].id,sizeof ids[0]);
    }
    release();return n;
}
void mod_ui_interaction(int enabled) {
    take(); if (active!=enabled) {active=enabled;++snapshot.session;if (!active) queued=intent_count=0;} release();
}
int mod_ui_submit(const ModAction *a) {
    int ok=0;take();
    if (!memchr(a->mod,0,sizeof a->mod) || !memchr(a->field,0,sizeof a->field)) goto done;
    if (!active || stopped || a->generation!=snapshot.generation || a->session!=snapshot.session) goto done;
    int m=-1,f=-1;
    for (int i=0;i<snapshot.count;++i) if (!strcmp(a->mod,snapshot.mods[i].id)) m=i;
    if (m<0 || snapshot.mods[m].status!=MOD_LOADED) goto done;
    for (int i=0;i<snapshot.mods[m].field_count;++i) if (!strcmp(a->field,snapshot.mods[m].fields[i].id)) f=i;
    if (f<0) goto done;
    ModField *field=&snapshot.mods[m].fields[f];
    if (a->type!=field->type || a->value<field->minimum || a->value>field->maximum) goto done;
    for (int i=0;i<queued;++i) if (!strcmp(a->mod,queue[i].mod) && !strcmp(a->field,queue[i].field)) {queue[i]=*a;ok=1;goto done;}
    if (queued<MOD_ACTION_MAX) {queue[queued++]=*a;ok=1;snapshot.notice[0]=0;}
    else snprintf(snapshot.notice,sizeof snapshot.notice,"Settings queue is full; try again.");
 done: release();return ok;
}
int mod_ui_action_current(const ModAction *a) {take();int ok=!stopped&&active&&a->generation==snapshot.generation&&a->session==snapshot.session;release();return ok;}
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
static int setting_name(const char *id,int copy,char *out,size_t size) {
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

#define SETTINGS_BYTES 4096   // the most a settings file has: a longer one is not read
// One writer at a time: a save reads the file, may copy it and writes it again, and pages save from more than one thread.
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
    int lost;                   // a save would lose something: the whole file, a line that is no "key=value", or an unfit value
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
                    else {if(!(seen&bit)||(s.fit&bit))++s.unfit;s.fit&=~bit;s.lost=1;}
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
// "version=1" and the page's values. The length.
static size_t page_text(const ModView *view,char *out,size_t cap) {
    size_t at=(size_t)snprintf(out,cap,"version=1\n");
    for(int i=0;i<view->field_count;++i) {
        const ModField *f=&view->fields[i];
        if(f->type==MOD_ENUM)at+=(size_t)snprintf(out+at,cap-at,"%s=e:%s\n",f->id,f->options[f->value].id);
        else at+=(size_t)snprintf(out+at,cap-at,"%s=%c:%d\n",f->id,f->type==MOD_BOOL?'b':'i',f->value);
    }
    return at;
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
}
void mod_settings_load(ModView *view) {
    if(!directory[0])return;
    files_take();
    load_page(view);
    files_release();
}
// Appends the kept lines, whole ones only, up to SETTINGS_BYTES: when not all have room, those of the settings' old names
// come first, which the version before needs. 0 when some were left out.
static int keep_lines(const ModView *page,char *data,size_t *at,char *kept,size_t n) {
    if(*at+n<=SETTINGS_BYTES){memcpy(data+*at,kept,n);*at+=n;return 1;}
    ModWas *was=names_open(page,1);
    for(int pass=0;pass<2;++pass) {
        for(char *line=kept;line<kept+n;) {
            char *end=memchr(line,'\n',(size_t)(kept+n-line)),*eq=memchr(line,'=',(size_t)(end-line));
            const size_t len=(size_t)(end+1-line);
            *eq=0;
            const int turn=was&&old_names->named(was,line)?0:1;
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
    char path[4096],old[SETTINGS_BYTES+1],data[SETTINGS_BYTES+1],name[80]="";
    if(!setting_path(view->id,0,path,sizeof path)) {set_note(view,MOD_NOTE_NO_PLACE,0,NULL);view->persistence_dirty=1;return 0;}
    plat_file_mkdir_p(directory);
    size_t n=0;
    const int result=settings_read(view->id,0,old,SETTINGS_BYTES,&n);
    if(result==SETTINGS_ELSEWHERE) {set_note(view,MOD_NOTE_NO_PLACE,0,NULL);view->persistence_dirty=1;return 0;}
    int ok=1,copy=0,lost=result<0;
    if(result>0)old[n]=0;
    size_t at=page_text(view,data,sizeof data);
    if(result>0) {
        const Stored s=stored_read(view,NULL,old,n);
        lost=s.lost||(!s.whole&&view->stored_unread);   // unread: read now, not at the start: its values are none of this page's
        if(!keep_lines(view,data,&at,old,s.whole?0:s.kept))lost=1;
    }
    if(lost)ok=(copy=keep_file(view->id,result<0))>0;
    if(copy)setting_name(view->id,copy,name,sizeof name);
    ok=ok&&plat_file_write_atomic(path,data,at);
    if(!ok&&copy&&result<0&&setting_path(view->id,copy,old,sizeof old))plat_fs_rename(old,path,1);   // back in its place
    view->persistence_dirty=!ok;
    if(ok)view->stored_unread=0;
    set_note(view,!ok?MOD_NOTE_FAILED:copy?MOD_NOTE_SAVED_COPY:MOD_NOTE_SAVED,0,name);
    return ok;
}
int mod_settings_save(ModView *view) {
    files_take();
    const int ok=save_page(view);
    files_release();
    return ok;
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
