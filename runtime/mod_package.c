#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
// Read and validate all source snapshots before Lua executes any package.
#include "mod_internal.h"
#include "mod_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
static int identifier(const char *s) {
    size_t n=strlen(s);
    if (!n || n>64 || s[0]<'a' || s[0]>'z') return 0;
    for (size_t i=1;i<n;++i) if (!((s[i]>='a'&&s[i]<='z') || (s[i]>='0'&&s[i]<='9') || s[i]=='_' || s[i]=='-' || s[i]=='.')) return 0;
    return 1;
}
static void diagnostic(ModLog log,const char *id,const char *reason) {
    char line[256]; snprintf(line,sizeof line,"mods: %s: %s",id,reason); log(line);
}
// Root is an explicit trusted installation path. Children are fixed validated components.
static char *snapshot(const char *root,const char *id,const char *name,size_t limit,size_t *length) {
    char *data=NULL; *length=(size_t)-1;
#ifdef _WIN32
    char path[4096]; wchar_t wide[4096];
    if (snprintf(path,sizeof path,"%s",root)>=(int)sizeof path) return NULL;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,4096)) return NULL;
    DWORD attrs=GetFileAttributesW(wide);
    if (attrs==INVALID_FILE_ATTRIBUTES || (attrs&FILE_ATTRIBUTE_REPARSE_POINT) || !(attrs&FILE_ATTRIBUTE_DIRECTORY)) { if (attrs==INVALID_FILE_ATTRIBUTES && (GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND)) *length=0; return NULL; }
    if (id) {
        if (snprintf(path,sizeof path,"%s/%s",root,id)>=(int)sizeof path) return NULL;
        if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,4096)) return NULL;
        attrs=GetFileAttributesW(wide);
        if (attrs==INVALID_FILE_ATTRIBUTES || (attrs&FILE_ATTRIBUTE_REPARSE_POINT) || !(attrs&FILE_ATTRIBUTE_DIRECTORY)) return NULL;
    }
    int written=id?snprintf(path,sizeof path,"%s/%s/%s",root,id,name):snprintf(path,sizeof path,"%s/%s",root,name);
    if (written<0 || written>=(int)sizeof path) return NULL;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,4096)) return NULL;
    HANDLE file=CreateFileW(wide,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,NULL);
    if (file==INVALID_HANDLE_VALUE) { if (GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND) *length=0; return NULL; }
    BY_HANDLE_FILE_INFORMATION info; LARGE_INTEGER size;
    if (GetFileInformationByHandle(file,&info) && !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) && GetFileSizeEx(file,&size) && size.QuadPart>=0 && (unsigned long long)size.QuadPart<=limit) {
        size_t n=(size_t)size.QuadPart; data=malloc(n+1); DWORD got=0;
        if (data && ReadFile(file,data,(DWORD)n,&got,NULL) && got==n) { data[n]=0; *length=n; }
        else { free(data); data=NULL; }
    }
    CloseHandle(file);
#else
    int dir=open(root,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (dir<0) { if (errno==ENOENT) *length=0; return NULL; }
    if (id) { int child=openat(dir,id,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC); close(dir); dir=child; }
    if (dir<0) return NULL;
    int file=openat(dir,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC); close(dir);
    if (file<0) { if (errno==ENOENT) *length=0; return NULL; }
    struct stat st;
    if (!fstat(file,&st) && S_ISREG(st.st_mode) && st.st_size>=0 && (unsigned long long)st.st_size<=limit) {
        size_t n=(size_t)st.st_size, at=0; data=malloc(n+1);
        if (data) {
            while (at<n) { ssize_t got=read(file,data+at,n-at); if (got<=0) break; at+=(size_t)got; }
            char extra; ssize_t tail=read(file,&extra,1);
            if (at==n && tail==0) { data[n]=0; *length=n; }
            else { free(data); data=NULL; }
        }
    }
    close(file);
#endif
    return data;
}
static int version(const char *s) {
    int dots=0, digits=0;
    if (!*s || strlen(s)>31) return 0;
    for (;*s;++s) { if (*s=='.') { if (!digits || ++dots>2) return 0; digits=0; } else if (*s>='0'&&*s<='9') ++digits; else return 0; }
    return dots==2 && digits;
}
static int manifest(ModPackage *m,char *s,size_t size) {
    if (memchr(s,0,size)) return 0;
    unsigned fields=0;
    for (char *line=s;line;) {
        char *next=strchr(line,'\n'); if (next) *next++=0;
        size_t n=strlen(line); if (n && line[n-1]=='\r') line[--n]=0;
        if (n && line[0]!='#') {
            char *value=strchr(line,'='); if (!value) return 0; *value++=0;
            unsigned field=0;
            if (!strcmp(line,"id")) { field=1; if (strcmp(value,m->id)) return 0; }
            else if (!strcmp(line,"api")) { field=2; if (strcmp(value,"1") && strcmp(value,"2")) {strcpy(m->diagnostic,"Incompatible API: this host offers api=1 and api=2.");return 0;} m->api=value[0]-'0'; }
            else if (!strcmp(line,"language")) { field=4; if (strcmp(value,"lua55-basic-v1")) {strcpy(m->diagnostic,"Incompatible language: requires lua55-basic-v1.");return 0;} }
            else if (!strcmp(line,"version")) { field=8; if (!version(value)) {strcpy(m->diagnostic,"Invalid package version; expected three numeric components.");return 0;} strcpy(m->version,value); }
            else if (!strcmp(line,"name")) { field=32; if (!*value || strlen(value)>96) return 0; strcpy(m->name,value); }
            else if (!strcmp(line,"coop")) { field=64; if (strcmp(value,"shared") && strcmp(value,"local") && strcmp(value,"never")) {strcpy(m->diagnostic,"Invalid coop; expected shared, local or never.");return 0;} m->local=value[0]=='l'; }
            else if (!strcmp(line,"requires")) {
                field=16;
                while (*value) {
                    char *comma=strchr(value,','); if (comma) *comma=0;
                    if (!identifier(value) || m->require_count==MOD_REQUIRES_MAX) return 0;
                    for (int j=0;j<m->require_count;++j) if (!strcmp(m->requires[j],value)) return 0;
                    strcpy(m->requires[m->require_count++],value);
                    if (!comma) break;
                    value=comma+1; if (!*value) return 0;
                }
            } else return 0;
            if (fields&field) return 0;
            fields|=field;
        }
        line=next;
    }
    return (fields&15)==15;
}
// A package without mod.ini: its mod.json (the data mods' file, docs/mod-state.md) may name its script
// ("script": "main.lua", a file name of lower case letters, digits, '_' and '-' ending in .lua, or in .wasm: mod_wasm.h) with "version" (x.y.z;
// a bare number N reads as N.0.0), "name", "api" (1 or 2, default 2) and "coop" ("shared", the default, "local", or "never":
// accepted, and treated as "shared"; this version doesn't keep such a mod out of co-op yet). Its "id", when there, must be the folder's.
// Only these top-level members are read. Escaped characters in strings are stepped over (so a card's "Kill \"Chain\""
// placed before "script" loses nothing); a value read here that holds one is not read, and the key sought never has
// one. 1 with the script's file name in script.
static int json_manifest(ModPackage *m,const char *s,size_t size,char *script,size_t cap) {
    const char *end=s+size,*v;size_t n;int str;
    if((v=json_value(s,end,"id",&str,&n))&&(!str||n!=strlen(m->id)||memcmp(v,m->id,n)))return 0;
    if(!(v=json_value(s,end,"script",&str,&n))||!str||n>=cap)return 0;
    const size_t stem=json_script_stem(v,n);if(!stem)return 0;m->wasm=stem==n-5;
    for(size_t i=0;i<stem;++i)if(!((v[i]>='a'&&v[i]<='z')||(v[i]>='0'&&v[i]<='9')||v[i]=='_'||v[i]=='-'))return 0;
    memcpy(script,v,n);script[n]=0;
    // a build that can't run it leaves the whole mod out only when mod.json says what it needs
    if(m->wasm&&!json_lists(s,end,"requires","wasm-mods")){strcpy(m->diagnostic,"a .wasm script needs \"requires\": [\"wasm-mods\"] in mod.json");return 0;}
    m->api=2;if((v=json_value(s,end,"api",&str,&n))){if(str||n!=1||(v[0]!='1'&&v[0]!='2'))return 0;m->api=v[0]-'0';}
    if(m->wasm&&m->api!=2){strcpy(m->diagnostic,"a .wasm script is api 2");return 0;}
    snprintf(m->version,sizeof m->version,"0.0.0");
    if((v=json_value(s,end,"version",&str,&n))&&str&&n&&n<24){char t[32];memcpy(t,v,n);t[n]=0;
        if(version(t))snprintf(m->version,sizeof m->version,"%s",t);else{int digits=1;for(size_t i=0;i<n;++i)digits&=t[i]>='0'&&t[i]<='9';if(digits&&n<10)snprintf(m->version,sizeof m->version,"%s.0.0",t);}}
    if((v=json_value(s,end,"name",&str,&n))&&str&&n&&n<=96){memcpy(m->name,v,n);m->name[n]=0;}
    if((v=json_value(s,end,"coop",&str,&n))){if(!str||!((n==6&&!memcmp(v,"shared",6))||(n==5&&(!memcmp(v,"local",5)||!memcmp(v,"never",5))))){strcpy(m->diagnostic,"Invalid \"coop\" in mod.json; expected \"shared\", \"local\" or \"never\".");return 0;}m->local=v[0]=='l';}
    return 1;
}
static ModPlan *plan_read(const char *root,ModLog log,void (*publish)(const ModView *)) {
    size_t length=0;
    char *enabled=snapshot(root,NULL,"enabled.txt",MOD_LIST_BYTES,&length);
    if (!enabled) { if (length) {diagnostic(log,"enabled.txt","unsafe, unreadable or oversized configuration; no packages loaded");return NULL;} enabled=calloc(1,1);length=0;if(!enabled)return NULL; }
    if (memchr(enabled,0,length)) { diagnostic(log,"enabled.txt","embedded NUL; no packages loaded"); free(enabled); return NULL; }
    ModPlan *plan=calloc(1,sizeof *plan); if (!plan) { free(enabled); return NULL; }
    if(strlen(root)>=sizeof plan->root){free(enabled);mod_packages_free(plan);return NULL;}
    strcpy(plan->root,root);
    for (char *line=enabled;line;) {
        char *next=strchr(line,'\n'); if (next) *next++=0;
        size_t n=strlen(line); if (n && line[n-1]=='\r') line[--n]=0;
        if (n && line[0]!='#') {
            if (!identifier(line)) diagnostic(log,"enabled.txt","invalid ID ignored");
            else {
                int found=-1;
                for (int i=0;i<plan->count;++i) if (!strcmp(plan->mods[i].id,line)) found=i;
                if (found>=0) { plan->mods[found].rejected=1; diagnostic(log,line,"duplicate enabled ID rejected"); }
                // Past MOD_LIMIT: the first MOD_LIMIT in the list run, the rest stay off. The Mods tab (mod_library.c,
                // lua_over_limit) and XCX Setup (installer/mods.py, set_enabled) refuse to turn on one more, and the
                // tab names any a hand-edited list leaves off.
                else if (plan->count==MOD_LIMIT) {char t[96];snprintf(t,sizeof t,"not loaded: only %d Lua mods can be on at once, and enabled.txt lists more",MOD_LIMIT);diagnostic(log,line,t);}
                else strcpy(plan->mods[plan->count++].id,line);
            }
        }
        line=next;
    }
    free(enabled);
    // Optional bounded inventory: absent IDs are displayed as disabled, never executed.
    char *catalog=snapshot(root,NULL,"catalog.txt",MOD_LIST_BYTES,&length);
    if (catalog && !memchr(catalog,0,length)) {
        for (char *line=catalog;line;) {
            char *next=strchr(line,'\n'); if(next)*next++=0;
            size_t n=strlen(line);if(n&&line[n-1]=='\r')line[--n]=0;
            if (identifier(line)) {
                int present=0;for(int i=0;i<plan->count;++i) if(!strcmp(plan->mods[i].id,line))present=1;
                if(!present && plan->count<MOD_LIMIT) {ModPackage *m=&plan->mods[plan->count++];strcpy(m->id,line);m->enabled=-1;}
            }
            line=next;
        }
    }
    free(catalog);
    for(int i=0;i<plan->count;++i) plan->mods[i].enabled=plan->mods[i].enabled!=-1;
    // Lexical tie-breaking is independent of directory enumeration and enabled-file order.
    for (int i=0;i<plan->count;++i) for (int j=i+1;j<plan->count;++j) if (strcmp(plan->mods[i].id,plan->mods[j].id)>0) { ModPackage temp=plan->mods[i]; plan->mods[i]=plan->mods[j]; plan->mods[j]=temp; }
    for (int i=0;i<plan->count;++i) {
        ModPackage *m=&plan->mods[i]; if (m->rejected) continue;
        char *text=snapshot(root,m->id,"mod.ini",4096,&length),script[64]="main.lua";
        if (!text && !length) { // no mod.ini: a mod.json that names a script
            text=snapshot(root,m->id,"mod.json",65536,&length);
            m->json=1;
            if (!text || memchr(text,0,length) || !json_manifest(m,text,length,script,sizeof script)) { m->rejected=1; if(!m->diagnostic[0])strcpy(m->diagnostic,"no mod.ini, and no mod.json naming a .lua or .wasm script with a valid id/api/version");diagnostic(log,m->id,m->diagnostic); }
        } else if (!text || !manifest(m,text,length)) { m->rejected=1; if(!m->diagnostic[0])strcpy(m->diagnostic,"invalid manifest/API/language/version");diagnostic(log,m->id,m->diagnostic); }
        if (!m->api) m->api=1;
        free(text);
        if (m->rejected || !m->enabled) {
            ModView view={0};strcpy(view.id,m->id);snprintf(view.name,sizeof view.name,"%s",m->name[0]?m->name:m->id);strcpy(view.version,m->version);
            view.status=m->enabled?MOD_INCOMPATIBLE:MOD_DISABLED;
            snprintf(view.diagnostic,sizeof view.diagnostic,"%s",m->enabled?"Manifest/API/language/version rejected":"Not enabled; restart after editing enabled.txt.");publish(&view);
            m->rejected=1;continue;
        }
        m->source=snapshot(root,m->id,script,m->wasm?MOD_WASM_LIMIT:MOD_SOURCE_LIMIT,&m->source_size);
        if (!m->source || (!m->wasm && m->source_size && (unsigned char)m->source[0]==27)) { m->rejected=1; strcpy(m->diagnostic,"missing/unsafe/oversized source or bytecode");diagnostic(log,m->id,m->diagnostic); }
    }
    for (int pass=0;pass<plan->count;++pass) for (int i=0;i<plan->count;++i) {
        ModPackage *m=&plan->mods[i]; if (m->rejected) continue;
        for (int d=0;d<m->require_count;++d) {
            int found=-1;
            for (int j=0;j<plan->count;++j) if (!strcmp(m->requires[d],plan->mods[j].id) && !plan->mods[j].rejected) found=j;
            if (found<0) { m->rejected=1; strcpy(m->diagnostic,"required package absent/disabled/rejected");diagnostic(log,m->id,m->diagnostic); break; }
            mod_set_add(&m->dependencies,found);
        }
    }
    // Preserve original indexes for dependency masks; core uses this topological order.
    ModSet ready={0};int any=0;
    for (int pass=0;pass<plan->count;++pass) for (int i=0;i<plan->count;++i) if (!plan->mods[i].rejected && mod_set_within(&plan->mods[i].dependencies,&ready)) {mod_set_add(&ready,i);any=1;}
    for (int i=0;i<plan->count;++i) if (!plan->mods[i].rejected && !mod_set_has(&ready,i)) { plan->mods[i].rejected=1; strcpy(plan->mods[i].diagnostic,"dependency cycle or blocked by cycle");diagnostic(log,plan->mods[i].id,plan->mods[i].diagnostic); }
    for(int i=0;i<plan->count;++i) {
        ModPackage *m=&plan->mods[i];ModView view={0};strcpy(view.id,m->id);snprintf(view.name,sizeof view.name,"%s",m->name[0]?m->name:m->id);strcpy(view.version,m->version);
        view.status=!m->enabled?MOD_DISABLED:m->rejected?MOD_INCOMPATIBLE:MOD_STARTING;
        if(view.status==MOD_DISABLED) strcpy(view.diagnostic,"Not enabled.");
        if(view.status==MOD_INCOMPATIBLE) snprintf(view.diagnostic,sizeof view.diagnostic,"%s",m->diagnostic[0]?m->diagnostic:"Package rejected; see log.");
        publish(&view);
    }
    plan->runnable=any;
    return plan;
}
ModPlan *mod_packages_read(const char *root, ModLog log) {
    ModPlan *plan=plan_read(root,log,mod_ui_publish);
    if (plan && !plan->runnable) { mod_packages_free(plan); return NULL; }
    return plan;
}
static void unpublished(const ModView *view) { (void)view; }
int mod_package_needed(const ModPlan *p,int at) {
    for (int j=0;j<p->count;++j) if (p->mods[j].enabled && !p->mods[j].rejected && mod_set_has(&p->mods[j].dependencies,at)) return 1;
    return 0;
}
ModPlan *mod_packages_look(const char *root, ModLog log) { return plan_read(root,log,unpublished); }
void mod_packages_free(ModPlan *plan) { if (plan) { for (int i=0;i<plan->count;++i) free(plan->mods[i].source); free(plan); } }
