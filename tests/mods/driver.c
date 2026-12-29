#include "mod_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
static void report(const char *s) { puts(s); }
static int cancel,step_now;
static int cancelled(void) { return cancel; }
static void mark(ModPlan *p,int start) {   // as mods.c's; a folder with romfs-<n> in it has a part for the start from step n on
    for (int i=0;i<p->count;++i) {
        ModPackage *m=&p->mods[i]; char part[4300]; snprintf(part,sizeof part,"%s/%s/romfs-%d",p->root,m->id,step_now); FILE *f=fopen(part,"rb"); if (f) fclose(f);
        m->at_start=f || !m->json || m->api<2; m->in_play=!m->at_start && !(start && mod_package_needed(p,i));
    }
}
// MOD_TEST_SWITCH="a b;b;*200 b;a": the mods on at each step while the runtime goes on ("*200 b": off and on 200 times).
// Before step n, a file <mods>/step-<n>-<id> takes the place of that mod's main.lua (an update).
static void one_switch(ModRuntime *runtime,const char *root,const char *ids) {
    char path[4200]; snprintf(path,sizeof path,"%s/enabled.txt",root); FILE *f=fopen(path,"wb"); if (!f) exit(3);
    for (;*ids;++ids) fputc(*ids==' '?'\n':*ids,f);
    fclose(f);
    ModPlan *now=mod_packages_look(root,report); if (!now) exit(4);
    mark(now,0); const int wait=getenv("MOD_TEST_WAIT")!=NULL,left=mod_runtime_switch(runtime,now,wait); mod_packages_free(now);
    if (left) { printf("switch: %d waiting\n",left); now=mod_packages_look(root,report); mark(now,0); mod_runtime_switch(runtime,now,0); mod_packages_free(now); }
}
static void views(void) {
    static ModSnapshot s; mod_ui_snapshot(&s);
    for (int i=0;i<s.count;++i) printf("view: %s status %d start %d page %s fields %d: %s\n",s.mods[i].id,s.mods[i].status,s.mods[i].at_start,s.mods[i].page_id,s.mods[i].field_count,s.mods[i].diagnostic);
}
static void switches(ModRuntime *runtime,const char *root,char *steps) {
    int n=1;
    for (char *step=steps;step;++n) {
        char *next=strchr(step,';'); if (next) *next++=0;
        printf("step %d: %s\n",n,step); step_now=n;
        char from[4200],to[4200]; char ids[512]; snprintf(ids,sizeof ids,"%s",step);
        for (char *id=strtok(ids," ");id;id=strtok(NULL," ")) {
            snprintf(from,sizeof from,"%s/step-%d-%s",root,n,id); snprintf(to,sizeof to,"%s/%s/main.lua",root,id);
            FILE *f=fopen(from,"rb"); if (!f) continue;
            fclose(f); remove(to); if (rename(from,to)) exit(5);
        }
        if (step[0]=='*') { char *ids2=strchr(step,' ')+1; for (int k=atoi(step+1);k>0;--k) { one_switch(runtime,root,""); one_switch(runtime,root,ids2); } }
        else one_switch(runtime,root,step);
        for (int i=0;i<4;++i) mod_runtime_actions(runtime,cancelled);
        views(); step=next;
    }
}
int main(int argc,char **argv) {
    if (argc<2) return 2;
    const char *steps=getenv("MOD_TEST_SWITCH");
    ModPlan *plan=mod_packages_read(argv[1],report);
    if (!plan && steps) { plan=calloc(1,sizeof *plan); if (!plan) return 3; snprintf(plan->root,sizeof plan->root,"%s",argv[1]); }   // as mods.c starts one
    if (plan) mark(plan,1);
    if (!plan) { puts("no runtime"); return 0; }
    // Optional snapshot test: replace the file only after native validation has read it.
    if (argc==3) { FILE *f=fopen(argv[2],"wb"); if (!f) return 3; fputs("error('changed after validation')",f); fclose(f); }
    const char *author=getenv("MOD_TEST_AUTHOR");   // author mode with this seed
    if (author) mod_runtime_author((unsigned)strtoul(author,NULL,10));
    ModRuntime *runtime=mod_runtime_start(plan,report,cancelled);
    while (mod_runtime_event(runtime,cancelled)) puts("dispatch deferred");
    const char *game=getenv("MOD_TEST_GAME");
    if (game && !strncmp(game,"bench:",6)) { // game_stub.c's N events: the mod thread's time per event, handlers included
        struct timespec a,b; long n=atol(game+6); timespec_get(&a,TIME_UTC);
        int idle=0,quiet=author?64:4;   // author mode: until held events have come due
        while (idle<quiet) idle = mod_runtime_actions(runtime,cancelled) ? 0 : idle+1;
        timespec_get(&b,TIME_UTC);
        printf("bench lua %ld events: %.1f ns per event\n",n,((b.tv_sec-a.tv_sec)*1e9+(b.tv_nsec-a.tv_nsec))/(double)n);
    } else if (game && author) { // held events come due as the stub's clock moves on: until a long quiet
        int idle=0; while (idle<64) idle = mod_runtime_actions(runtime,cancelled) ? 0 : idle+1;
    } else if (game) for (int i=0;i<8;++i) mod_runtime_actions(runtime,cancelled); // game events (game_stub.c)
    if (steps) { char s[2048]; snprintf(s,sizeof s,"%s",steps); switches(runtime,argv[1],s); }
    cancel=1;
    mod_runtime_stop(runtime); runtime=NULL;
    mod_runtime_event(runtime,cancelled); mod_runtime_stop(runtime);
    mod_packages_free(plan);
    return 0;
}
