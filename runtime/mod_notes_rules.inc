// Written by tools/gen_mod_rules.py from tools/data/mod-check/mod-rules.json: change that and run it again.

#define CATEGORY_WORDS "|other|battle|exploration|story|characters|gear|visuals|audio|interface|quality-of-life|cheats|online|classic|progress|content|"
static const char *const LANGUAGES[] = {"en", "ja", "fr", "de", "it", "es", "ko", "nl", "pt", "zh-Hans", "zh-Hant"};

static const Spec ANY = {.kind = K_ANY};
static const Spec T64 = {.kind = K_TEXT, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 64};
static const Spec T96 = {.kind = K_TEXT, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 96};
static const Spec T160 = {.kind = K_TEXT, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 160};
static const Spec T399 = {.kind = K_TEXT, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_VALUE, .hi = 399};
static const Spec LINK = {.kind = K_LINK, .effect = MOD_EFFECT_VALUE};
static const Spec PICTURE = {.kind = K_PICTURE, .effect = MOD_EFFECT_VALUE};
static const Spec LANG160 = {.kind = K_MAP, .effect = MOD_EFFECT_VALUE, .langs = 1, .item = &T160};
static const Spec POINTS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 6, .item = &T160};
static const Key SHOT_OBJECT_KEYS[] = {
    {"file", &PICTURE, KEY_NEED},
    {"caption", &T160, 0},
    {"text", &LANG160, 0},
    {NULL, NULL, 0}};
static const Spec SHOT_OBJECT = {.kind = K_OBJECT, .effect = MOD_EFFECT_ENTRY, .keys = SHOT_OBJECT_KEYS};
static const Spec SHOT = {.kind = K_PICTURE, .effect = MOD_EFFECT_ENTRY, .object = &SHOT_OBJECT};
static const Spec GALLERY = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 8, .item = &SHOT};
static const Spec CATEGORY = {.kind = K_CATEGORY, .effect = MOD_EFFECT_VALUE};
static const Spec CATEGORIES = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &CATEGORY, .text = &CATEGORY};
static const Spec TAG = {.kind = K_TAG, .effect = MOD_EFFECT_ENTRY};
static const Spec TAGS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 8, .item = &TAG};
static const Spec BOOL = {.kind = K_BOOL, .effect = MOD_EFFECT_VALUE};
static const Spec HUE = {.kind = K_WHOLE, .effect = MOD_EFFECT_VALUE, .hi = 359};
static const Key LINKS_KEYS[] = {
    {"docs", &LINK, 0},
    {"source", &LINK, 0},
    {"support", &LINK, 0},
    {NULL, NULL, 0}};
static const Spec LINKS = {.kind = K_OBJECT, .effect = MOD_EFFECT_VALUE, .keys = LINKS_KEYS};
static const Key CARD_WORDS_KEYS[] = {
    {"name", &T96, 0},
    {"tagline", &T160, 0},
    {"points", &POINTS, 0},
    {"saves_need", &T399, 0},
    {NULL, NULL, 0}};
static const Spec CARD_WORDS = {.kind = K_OBJECT, .effect = MOD_EFFECT_VALUE, .keys = CARD_WORDS_KEYS};
static const Spec CARD_LANGS = {.kind = K_MAP, .effect = MOD_EFFECT_VALUE, .langs = 1, .item = &CARD_WORDS};
static const Key CARD_KEYS[] = {
    {"author", &T64, 0},
    {"tagline", &T160, 0},
    {"points", &POINTS, 0},
    {"category", &CATEGORIES, 0},
    {"tags", &TAGS, 0},
    {"library", &BOOL, 0},
    {"cover", &PICTURE, 0},
    {"icon", &PICTURE, 0},
    {"gallery", &GALLERY, 0},
    {"shots", &GALLERY, 0},
    {"hue", &HUE, 0},
    {"video", &LINK, 0},
    {"links", &LINKS, 0},
    {"text", &CARD_LANGS, 0},
    {NULL, NULL, 0}};
static const Spec CARD = {.kind = K_OBJECT, .effect = MOD_EFFECT_VALUE, .keys = CARD_KEYS};
static const Spec CREDIT_NAMES = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 16, .item = &T64};
static const Key CREDIT_KEYS[] = {
    {"group", &T96, KEY_NEED},
    {"names", &CREDIT_NAMES, 0},
    {"line", &T160, 0},
    {"text", &LANG160, 0},
    {NULL, NULL, 0}};
static const Spec CREDIT = {.kind = K_OBJECT, .effect = MOD_EFFECT_ENTRY, .keys = CREDIT_KEYS};
static const Spec CREDITS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 8, .item = &CREDIT};
static const Spec SAVES_WHICH = {.kind = K_WORD, .effect = MOD_EFFECT_SAVES, .words = "|every|new|marked|none|"};
static const Spec SAVES_FLAG = {.kind = K_NAME, .effect = MOD_EFFECT_SAVES, .over = MOD_EFFECT_SAVES, .lo = 1, .hi = 95};
static const Key SAVES_NEED_KEYS[] = {
    {"which", &SAVES_WHICH, KEY_NEED},
    {"flag", &SAVES_FLAG, 0},
    {"text", &T399, 0},
    {NULL, NULL, 0}};
static const Spec SAVES_NEED = {.kind = K_OBJECT, .effect = MOD_EFFECT_SAVES, .keys = SAVES_NEED_KEYS};
static const Spec SCOPE = {.kind = K_WORD, .effect = MOD_EFFECT_DEFAULT, .words = "|all|save|"};
static const Spec COOP = {.kind = K_WORD, .effect = MOD_EFFECT_DEFAULT, .words = "|shared|local|never|"};
static const Spec APPLIES = {.kind = K_WORD, .effect = MOD_EFFECT_DEFAULT, .words = "|live|area|load|restart|"};
static const Spec MOD_ID = {.kind = K_ID, .effect = MOD_EFFECT_ENTRY, .hi = 64};
static const Spec MOD_RANGE = {.kind = K_TEXT, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_VALUE, .hi = 31};
static const Key DEP_OBJECT_KEYS[] = {
    {"id", &MOD_ID, KEY_NEED},
    {"version", &MOD_RANGE, 0},
    {NULL, NULL, 0}};
static const Spec DEP_OBJECT = {.kind = K_OBJECT, .effect = MOD_EFFECT_ENTRY, .keys = DEP_OBJECT_KEYS};
static const Spec DEP = {.kind = K_ID, .effect = MOD_EFFECT_ENTRY, .hi = 64, .object = &DEP_OBJECT};
static const Spec DEPS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 16, .item = &DEP};
static const Spec CAPABILITY = {.kind = K_ID, .effect = MOD_EFFECT_MOD, .hi = 63};
static const Spec REQUIRES = {.kind = K_LIST, .effect = MOD_EFFECT_MOD, .item = &CAPABILITY};
static const Spec GAME_VERSION = {.kind = K_VERSIONS, .effect = MOD_EFFECT_MOD};
static const Spec GAME_VERSIONS = {.kind = K_LIST, .effect = MOD_EFFECT_MOD, .over = MOD_EFFECT_MOD, .hi = 8, .item = &GAME_VERSION};
static const Spec ALL_OR_NOTHING = {.kind = K_BOOL, .effect = MOD_EFFECT_MOD};
static const Spec WHEN = {.kind = K_WHEN, .effect = MOD_EFFECT_MOD};
static const Spec FOLDER = {.kind = K_FOLDER, .effect = MOD_EFFECT_MOD};
static const Key VARIANT_KEYS[] = {
    {"when", &WHEN, KEY_NEED},
    {"romfs", &FOLDER, KEY_NEED},
    {NULL, NULL, 0}};
static const Spec VARIANT = {.kind = K_OBJECT, .effect = MOD_EFFECT_MOD, .closed = MOD_EFFECT_MOD, .notes = 1, .keys = VARIANT_KEYS};
static const Spec VARIANTS = {.kind = K_LIST, .effect = MOD_EFFECT_MOD, .over = MOD_EFFECT_MOD, .hi = 8, .item = &VARIANT};
static const Spec NAME = {.kind = K_NAME, .effect = MOD_EFFECT_STATE, .over = MOD_EFFECT_STATE, .lo = 1, .hi = 95};
static const Spec NUMBER32 = {.kind = K_WHOLE, .effect = MOD_EFFECT_STATE, .hi = -1};
static const Spec ANSWER = {.kind = K_ANSWER, .effect = MOD_EFFECT_VALUE};
static const Spec NEIGHBOR = {.kind = K_NAME, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_VALUE, .hi = 159};
static const Spec REGION_SET = {.kind = K_ID, .effect = MOD_EFFECT_VALUE, .hi = 63};
static const Spec GAME_REGION = {.kind = K_WHOLE, .effect = MOD_EFFECT_STATE, .over = MOD_EFFECT_ENTRY, .hi = 23};
static const Spec REF = {.kind = K_NAME, .effect = MOD_EFFECT_STATE};
static const Spec REFS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 8, .item = &REF};
static const Spec TABLE = {.kind = K_NAME, .effect = MOD_EFFECT_STATE, .lo = 1, .hi = 0};
static const Key FLAG_KEYS[] = {
    {"name", &NAME, KEY_NEED},
    {"type", &NUMBER32, 0},
    {"answer", &ANSWER, 0},
    {"id", &NUMBER32, KEY_NUMBER},
    {NULL, NULL, 0}};
static const Spec FLAG = {.kind = K_OBJECT, .effect = MOD_EFFECT_STATE, .keys = FLAG_KEYS};
static const Key REGION_OBJECT_KEYS[] = {
    {"name", &NAME, KEY_NEED},
    {"after", &NEIGHBOR, 0},
    {"before", &NEIGHBOR, 0},
    {"set", &REGION_SET, 0},
    {"game", &GAME_REGION, 0},
    {"id", &NUMBER32, KEY_NUMBER},
    {NULL, NULL, 0}};
static const Spec REGION_OBJECT = {.kind = K_OBJECT, .effect = MOD_EFFECT_STATE, .keys = REGION_OBJECT_KEYS};
static const Key REWARD_KEYS[] = {
    {"name", &NAME, KEY_NEED},
    {"index", &NUMBER32, KEY_NUMBER},
    {NULL, NULL, 0}};
static const Spec REWARD = {.kind = K_OBJECT, .effect = MOD_EFFECT_STATE, .keys = REWARD_KEYS};
static const Key ROW_KEYS[] = {
    {"name", &NAME, KEY_NEED},
    {"table", &TABLE, KEY_NEED},
    {"refs", &REFS, KEY_NUMBER},
    {"id", &NUMBER32, KEY_NUMBER},
    {NULL, NULL, 0}};
static const Spec ROW = {.kind = K_OBJECT, .effect = MOD_EFFECT_STATE, .keys = ROW_KEYS};
static const Key PLACE_KEYS[] = {
    {"name", &NAME, KEY_NEED},
    {"id", &NUMBER32, KEY_NUMBER},
    {NULL, NULL, 0}};
static const Spec PLACE = {.kind = K_OBJECT, .effect = MOD_EFFECT_STATE, .keys = PLACE_KEYS};
static const Spec FLAGS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &FLAG};
static const Spec REWARDS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &REWARD};
static const Spec ROWS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &ROW};
static const Spec PLACES = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &PLACE};
static const Spec REGIONS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 16, .item = &REGION_OBJECT};
static const Spec FEATURE = {.kind = K_ID, .effect = MOD_EFFECT_STATE, .hi = 63};
static const Spec FEATURES = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .over = MOD_EFFECT_CUT, .hi = 8, .item = &FEATURE};
static const Spec OPTION = {.kind = K_OPTION, .effect = MOD_EFFECT_VALUE};
static const Spec OPTION_KEYS = {.kind = K_MAP, .effect = MOD_EFFECT_VALUE, .item = &OPTION};
static const Spec OPTIONS = {.kind = K_MAP, .effect = MOD_EFFECT_VALUE, .item = &OPTION_KEYS};
static const Spec P96 = {.kind = K_TEXT, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 96};
static const Spec P400 = {.kind = K_TEXT, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 400};
static const Spec P32 = {.kind = K_TEXT, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 32};
static const Spec PAGE_ID = {.kind = K_ID, .effect = MOD_EFFECT_PAGE, .hi = 64};
static const Spec PAGE_BOOL = {.kind = K_BOOL, .effect = MOD_EFFECT_PAGE};
static const Spec PAGE_WHOLE = {.kind = K_WHOLE, .effect = MOD_EFFECT_PAGE, .lo = -1000000, .hi = 1000000};
static const Spec PAGE_TYPE = {.kind = K_WORD, .effect = MOD_EFFECT_PAGE, .words = "|bool|integer|enum|"};
static const Spec PAGE_APPLIES = {.kind = K_WORD, .effect = MOD_EFFECT_PAGE, .words = "|live|next-start|"};
static const Spec PAGE_ALIASES = {.kind = K_LIST, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .hi = 8, .item = &P32};
static const Spec PAGE_NEEDS = {.kind = K_TEXT, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 96};
static const Spec PAGE_FORM = {.kind = K_TEXT, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE};
static const Key PAGE_OPTION_KEYS[] = {
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"label", &P96, KEY_NEED | KEY_ONCE},
    {"description", &P400, KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec PAGE_OPTION = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .closed = MOD_EFFECT_PAGE, .notes = 1, .keys = PAGE_OPTION_KEYS};
static const Spec PAGE_OPTIONS = {.kind = K_LIST, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 2, .hi = 8, .item = &PAGE_OPTION};
static const Key FIELD_KEYS[] = {
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"label", &P96, KEY_NEED | KEY_ONCE},
    {"type", &PAGE_TYPE, KEY_NEED | KEY_ONCE},
    {"default", &ANY, KEY_NEED | KEY_ONCE},
    {"min", &ANY, KEY_ONCE},
    {"max", &ANY, KEY_ONCE},
    {"options", &ANY, KEY_ONCE},
    {"description", &P400, KEY_ONCE},
    {"applies", &PAGE_APPLIES, KEY_ONCE},
    {"shown_when", &PAGE_FORM, KEY_ONCE},
    {"aliases", &PAGE_ALIASES, KEY_ONCE},
    {"needs", &PAGE_NEEDS, KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec FIELD = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .closed = MOD_EFFECT_PAGE, .notes = 1, .keys = FIELD_KEYS};
static const Spec FIELDS = {.kind = K_LIST, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 8, .item = &FIELD};
static const Key SECTION_KEYS[] = {
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"title", &P96, KEY_NEED | KEY_ONCE},
    {"description", &P400, KEY_ONCE},
    {"fields", &FIELDS, KEY_NEED | KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec SECTION = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .closed = MOD_EFFECT_PAGE, .notes = 1, .keys = SECTION_KEYS};
static const Spec SECTIONS = {.kind = K_LIST, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 4, .item = &SECTION};
static const Spec PAGE_VERSION = {.kind = K_WHOLE, .effect = MOD_EFFECT_PAGE, .lo = 1, .hi = 2};
static const Spec PAGE_LANG = {.kind = K_MAP, .effect = MOD_EFFECT_PAGE, .item = &ANY};
static const Spec PAGE_LANGS = {.kind = K_MAP, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .hi = 8, .item = &PAGE_LANG};
static const Key PAGE_2_KEYS[] = {
    {"version", &PAGE_VERSION, KEY_NEED | KEY_ONCE},
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"title", &P96, KEY_NEED | KEY_ONCE},
    {"description", &P400, KEY_ONCE},
    {"fields", &FIELDS, KEY_ONCE},
    {"sections", &SECTIONS, KEY_ONCE},
    {"text", &PAGE_LANGS, KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec PAGE_2 = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .closed = MOD_EFFECT_PAGE, .notes = 1, .keys = PAGE_2_KEYS};
static const Key FIELD_1_KEYS[] = {
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"label", &P96, KEY_NEED | KEY_ONCE},
    {"type", &PAGE_TYPE, KEY_NEED | KEY_ONCE},
    {"default", &ANY, KEY_NEED | KEY_ONCE},
    {"min", &ANY, KEY_ONCE},
    {"max", &ANY, KEY_ONCE},
    {"options", &ANY, KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec FIELD_1 = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .keys = FIELD_1_KEYS};
static const Spec FIELDS_1 = {.kind = K_LIST, .effect = MOD_EFFECT_PAGE, .over = MOD_EFFECT_PAGE, .lo = 1, .hi = 8, .item = &FIELD_1};
static const Key PAGE_1_KEYS[] = {
    {"version", &PAGE_VERSION, KEY_NEED | KEY_ONCE},
    {"id", &PAGE_ID, KEY_NEED | KEY_ONCE},
    {"title", &P96, KEY_NEED | KEY_ONCE},
    {"fields", &FIELDS_1, KEY_NEED | KEY_ONCE},
    {"actions", &ANY, KEY_ONCE},
    {NULL, NULL, 0}};
static const Spec PAGE_1 = {.kind = K_OBJECT, .effect = MOD_EFFECT_PAGE, .keys = PAGE_1_KEYS};
static const Spec SETTINGS = {.kind = K_SETTINGS, .effect = MOD_EFFECT_PAGE};
static const Spec L_TEXT = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 0};
static const Spec L_KEEP = {.kind = K_WORD, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .words = "|save|load|"};
static const Spec L_MAX = {.kind = K_WHOLE, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = -1};
static const Key L_VALUE_KEYS[] = {
    {"keep", &L_KEEP, 0},
    {"max", &L_MAX, 0},
    {NULL, NULL, 0}};
static const Spec L_VALUE = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_VALUE_KEYS};
static const Spec L_VALUES = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .names = 1, .hi = 32, .item = &L_VALUE};
static const Spec L_TOAST = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 95};
static const Spec L_ROW = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 2, .hi = 2, .item = &L_MAX};
static const Spec L_TABLE = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 32, .item = &L_ROW};
static const Spec L_TABLES = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .names = 1, .hi = 8, .item = &L_TABLE};
static const Spec L_LANGS = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 10, .item = &L_TOAST};
static const Spec L_TEXTS = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .names = 1, .hi = 16, .item = &L_LANGS};
static const Key L_ANSWER_KEYS[] = {
    {"from", &L_TEXT, KEY_NEED},
    {"through", &L_TEXT, 0},
    {NULL, NULL, 0}};
static const Spec L_ANSWER = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_ANSWER_KEYS};
static const Spec L_ANSWERS = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 1, .item = &L_ANSWER};
static const Spec L_FEAT_NAME_TEXT = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 63};
static const Spec L_FEAT_NAME_LANGS = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 10, .item = &L_FEAT_NAME_TEXT};
static const Spec L_FEAT_NAME = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 63, .object = &L_FEAT_NAME_LANGS};
static const Spec L_FEAT_DESC_TEXT = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 191};
static const Spec L_FEAT_DESC_LANGS = {.kind = K_MAP, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 10, .item = &L_FEAT_DESC_TEXT};
static const Spec L_FEAT_DESC = {.kind = K_TEXT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 191, .object = &L_FEAT_DESC_LANGS};
static const Spec L_FEAT_ID = {.kind = K_ID, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 24};
static const Spec L_GOALS = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 4, .hi = 4, .item = &L_MAX};
static const Key L_RECORD_KEYS[] = {
    {"id", &L_FEAT_ID, KEY_NEED},
    {"name", &L_FEAT_NAME, KEY_NEED},
    {"desc", &L_FEAT_DESC, KEY_NEED},
    {"goals", &L_GOALS, KEY_NEED},
    {NULL, NULL, 0}};
static const Spec L_RECORD = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_RECORD_KEYS};
static const Spec L_RECORDS = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 8, .item = &L_RECORD};
static const Spec L_BOOL = {.kind = K_BOOL, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES};
static const Key L_FEATS_KEYS[] = {
    {"title", &L_FEAT_NAME, KEY_NEED},
    {"compact", &L_BOOL, 0},
    {"records", &L_RECORDS, KEY_NEED},
    {NULL, NULL, 0}};
static const Spec L_FEATS = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_FEATS_KEYS};
static const Spec L_EVENT = {.kind = K_WORD, .effect = MOD_EFFECT_RULES, .lo = 1, .words = "|enemy.defeated|save.loaded|zone.entered|fast.traveled|party.wiped|zone.moved|city.entered|chest.dropped|"};
static const Spec L_EVENTS = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .lo = 1, .hi = 0, .item = &L_EVENT, .text = &L_EVENT};
static const Spec L_LINES = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 8, .item = &L_TEXT};
static const Spec L_ACTION = {.kind = K_FIRST_WORD, .effect = MOD_EFFECT_RULES, .lo = 1, .words = "|set|add|sub|flag|give|toast|tutorial|feat-add|feat-raise|"};
static const Spec L_ACTIONS = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 8, .item = &L_ACTION};
static const Key L_RULE_KEYS[] = {
    {"on", &L_EVENTS, KEY_NEED},
    {"if", &L_LINES, 0},
    {"do", &L_ACTIONS, 0},
    {"else", &L_ACTIONS, 0},
    {NULL, NULL, 0}};
static const Spec L_RULE = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_RULE_KEYS};
static const Spec L_RULES = {.kind = K_LIST, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .hi = 64, .item = &L_RULE};
static const Key L_LOGIC_KEYS[] = {
    {"values", &L_VALUES, 0},
    {"tables", &L_TABLES, 0},
    {"texts", &L_TEXTS, 0},
    {"feats", &L_FEATS, KEY_ONCE},
    {"answers", &L_ANSWERS, 0},
    {"rules", &L_RULES, 0},
    {NULL, NULL, 0}};
static const Spec L_LOGIC = {.kind = K_OBJECT, .effect = MOD_EFFECT_RULES, .over = MOD_EFFECT_RULES, .closed = MOD_EFFECT_RULES, .keys = L_LOGIC_KEYS};
static const Spec WAS_VALUES = {.kind = K_MAP, .effect = MOD_EFFECT_ENTRY, .over = MOD_EFFECT_CUT, .hi = 16, .item = &ANY};
static const Key WAS_NAME_OBJECT_KEYS[] = {
    {"key", &MOD_ID, KEY_NEED},
    {"values", &WAS_VALUES, 0},
    {NULL, NULL, 0}};
static const Spec WAS_NAME_OBJECT = {.kind = K_OBJECT, .effect = MOD_EFFECT_ENTRY, .keys = WAS_NAME_OBJECT_KEYS};
static const Spec WAS_NAME = {.kind = K_ID, .effect = MOD_EFFECT_ENTRY, .hi = 64, .object = &WAS_NAME_OBJECT};
static const Spec WAS_NAMES = {.kind = K_LIST, .effect = MOD_EFFECT_ENTRY, .over = MOD_EFFECT_CUT, .hi = 8, .item = &WAS_NAME};
static const Spec WAS_SETTINGS = {.kind = K_MAP, .effect = MOD_EFFECT_ENTRY, .item = &WAS_NAMES};
static const Key WAS_KEYS[] = {
    {"settings", &WAS_SETTINGS, 0},
    {NULL, NULL, 0}};
static const Spec WAS = {.kind = K_OBJECT, .effect = MOD_EFFECT_ENTRY, .keys = WAS_KEYS};
static const Spec TOP_ID = {.kind = K_ID, .effect = MOD_EFFECT_STATE, .hi = 63};
static const Spec TOP_VERSION = {.kind = K_NAME, .effect = MOD_EFFECT_STATE, .over = MOD_EFFECT_STATE, .hi = 31};
static const Spec SCRIPT = {.kind = K_SCRIPT, .effect = MOD_EFFECT_SCRIPT};
static const Spec ART = {.kind = K_WHOLE, .effect = MOD_EFFECT_ENTRY, .over = MOD_EFFECT_ENTRY, .lo = 1, .hi = 2047};
static const Spec ARTS = {.kind = K_LIST, .effect = MOD_EFFECT_VALUE, .item = &ART};
static const Key POSITIONS_KEYS[] = {
    {"back", &ARTS, 0},
    {"side", &ARTS, 0},
    {NULL, NULL, 0}};
static const Spec POSITIONS = {.kind = K_OBJECT, .effect = MOD_EFFECT_VALUE, .keys = POSITIONS_KEYS};
static const Spec API = {.kind = K_WHOLE, .effect = MOD_EFFECT_SCRIPT, .lo = 1, .hi = 2};
static const Spec BUILD = {.kind = K_WORD, .effect = MOD_EFFECT_MOD, .words = "|facial-hair|"};
static const Key TOP_KEYS[] = {
    {"id", &TOP_ID, 0},
    {"name", &T96, 0},
    {"version", &TOP_VERSION, 0},
    {"card", &CARD, 0},
    {"scope", &SCOPE, 0},
    {"coop", &COOP, 0},
    {"applies", &APPLIES, 0},
    {"depends", &DEPS, 0},
    {"conflicts", &DEPS, 0},
    {"settings", &SETTINGS, KEY_ONCE},
    {"was", &WAS, 0},
    {"requires", &REQUIRES, 0},
    {"game_versions", &GAME_VERSIONS, 0},
    {"all_or_nothing", &ALL_OR_NOTHING, 0},
    {"logic", &L_LOGIC, 0},
    {"script", &SCRIPT, 0},
    {"tutorial", &ANY, 0},
    {"draw", &ANY, 0},
    {"menu", &ANY, 0},
    {"positions", &POSITIONS, 0},
    {"api", &API, 0},
    {"build", &BUILD, 0},
    {"features", &FEATURES, 0},
    {"options", &OPTIONS, 0},
    {"variants", &VARIANTS, 0},
    {"flags", &FLAGS, 0},
    {"regions", &REGIONS, 0},
    {"rewards", &REWARDS, 0},
    {"rows", &ROWS, 0},
    {"sites", &PLACES, 0},
    {"credits", &CREDITS, 0},
    {"saves_need", &SAVES_NEED, 0},
    {NULL, NULL, 0}};
static const Spec TOP = {.kind = K_OBJECT, .effect = MOD_EFFECT_FILE, .keys = TOP_KEYS};
static const Key INI_KEYS[] = {
    {"id", &ANY, KEY_NEED},
    {"api", &ANY, KEY_NEED},
    {"language", &ANY, KEY_NEED},
    {"version", &ANY, KEY_NEED},
    {"name", &ANY, 0},
    {"coop", &ANY, 0},
    {"requires", &ANY, 0},
    {NULL, NULL, 0}};
static const Spec INI = {.kind = K_OBJECT, .effect = MOD_EFFECT_SCRIPT, .closed = MOD_EFFECT_SCRIPT, .keys = INI_KEYS};
