#pragma once
// A mod.json's top-level members, for runtime/mod_package.c (json_manifest), runtime/mod_library.c (script_mod) and runtime/wasm_lib.c:
// one reader, so the Lua host and the Mods tab agree on what names a script.
#include <stddef.h>
#include <string.h>

// Where the value of a top-level member starts, NULL without one.
static inline const char *json_at(const char *s,const char *end,const char *key) {
    int depth=0;size_t klen=strlen(key);
    for(const char *p=s;p<end;++p){
        if(*p=='"'){const char *b=++p;while(p<end&&*p!='"'){if(*p=='\\')++p;++p;}if(p>=end)return NULL;
            if(depth==1&&(size_t)(p-b)==klen&&!memcmp(b,key,klen)){const char *q=p+1;while(q<end&&(*q==' '||*q=='\t'||*q=='\r'||*q=='\n'))++q;
                if(q<end&&*q==':'){++q;while(q<end&&(*q==' '||*q=='\t'||*q=='\r'||*q=='\n'))++q;return q<end?q:NULL;}}}
        else if(*p=='{'||*p=='[')++depth;else if(*p=='}'||*p==']')--depth;
    }return NULL;
}

// Its value when that is a string or a whole number.
static inline const char *json_value(const char *s,const char *end,const char *key,int *string,size_t *n) {
    const char *q=json_at(s,end,key);if(!q)return NULL;
    if(*q=='"'){const char *v=++q;while(q<end&&*q!='"'){if(*q=='\\')return NULL;++q;}if(q>=end)return NULL;*string=1;*n=(size_t)(q-v);return v;}
    const char *v=q;while(q<end&&*q>='0'&&*q<='9')++q;*string=0;*n=(size_t)(q-v);return q>v?v:NULL;
}

// 1 when the top level has a member of this name, whatever its value.
static inline int json_has(const char *text, size_t size, const char *key) { return json_at(text, text + size, key) != NULL; }

// A member that is an object, from its { to its }: its own members are read with the calls above and below. NULL for none or another kind.
static inline const char *json_object(const char *text, size_t size, const char *key, size_t *n) {
    const char *b = json_at(text, text + size, key), *end = text + size;
    if (!b || *b != '{') return NULL;
    int depth = 0;
    for (const char *p = b; p < end; p++) {
        if (*p == '"') { for (p++; p < end && *p != '"'; p++) if (*p == '\\') p++; }
        else if (*p == '{' || *p == '[') depth++;
        else if ((*p == '}' || *p == ']') && !--depth) return *n = (size_t)(p + 1 - b), b;
    }
    return NULL;
}

// 1 when the member is a list of strings with this one in it.
static inline int json_lists(const char *s,const char *end,const char *key,const char *item) {
    const size_t len=strlen(item);const char *q=json_at(s,end,key);
    if(!q||*q!='[')return 0;
    for(++q;q<end&&*q!=']';++q)if(*q=='"'){const char *v=++q;while(q<end&&*q!='"'){if(*q=='\\')++q;++q;}
        if(q<end&&(size_t)(q-v)==len&&!memcmp(v,item,len))return 1;}
    return 0;
}

// The length of a script's file name before its .lua or .wasm, 0 for another name.
static inline size_t json_script_stem(const char *v,size_t n) {
    return n>4&&!memcmp(v+n-4,".lua",4)?n-4:n>5&&!memcmp(v+n-5,".wasm",5)?n-5:0;
}

// 1 when the top-level "script" names a .lua or .wasm file: a script mod described by its mod.json.
static inline int json_names_script(const char *text, size_t size) {
    int str = 0;
    size_t n = 0;
    const char *v = json_value(text, text + size, "script", &str, &n);
    return v && str && json_script_stem(v, n);
}

// 1 when the top-level "draw" names a .wasm file (mod_draw.c) or there is a "menu" (a page, mod_screen.c): installer/mods.py,
// card_has_program, looks at the same.
static inline int json_names_module(const char *text, size_t size) {
    int str = 0;
    size_t n = 0;
    if (json_has(text, size, "menu")) return 1;
    const char *v = json_value(text, text + size, "draw", &str, &n);
    return v && str && n > 5 && !memcmp(v + n - 5, ".wasm", 5);
}

// A string of the top level, copied; 0 when it isn't there or doesn't fit.
static inline int json_copy(const char *text, size_t size, const char *key, char *out, size_t cap) {
    int str = 0;
    size_t n = 0;
    const char *v = json_value(text, text + size, key, &str, &n);
    if (!v || !str || n >= cap) return 0;
    memcpy(out, v, n), out[n] = 0;
    return 1;
}
