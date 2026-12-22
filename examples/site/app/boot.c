#include "catalog.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *sku;
    const char *name;
    int64_t     price;
    const char *about;
} TeaProduct;

static const TeaProduct CATALOG[] = {
    { "green-tea", "Green tea", 450,  "Sencha from Shizuoka." },
    { "black-tea", "Black tea", 390,  "Assam, strong and malty." },
    { "mug",       "Mug",       1200, "Stoneware, 350 ml." },
    { "teapot",    "Teapot",    3400, "Cast iron, 0.8 l." },
};
static const size_t CATALOG_LEN = sizeof(CATALOG) / sizeof(CATALOG[0]);

static bool contains_ci(const char *hay, const char *needle) {
    if (!needle || !*needle) return true;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

char *site_money_cents(int64_t cents) {
    char num[64];
    lyn_fmt_money_cents(cents, num, sizeof(num));
    return lyn_fmt("$%s", num);
}

static LynVal *product_to_val(const TeaProduct *tp) {
    LynVal *o = lyn_obj();
    lyn_obj_set_str(o, "sku", tp->sku);
    lyn_obj_set_str(o, "name", tp->name);
    lyn_obj_set_int(o, "price", tp->price);
    lyn_obj_set_str(o, "priceFormatted", site_money_cents(tp->price));
    lyn_obj_set_str(o, "about", tp->about);
    return lyn_p(o);
}

LynVal *site_catalog_find(const char *sku) {
    if (!sku || !*sku) return NULL;
    for (size_t i = 0; i < CATALOG_LEN; i++) {
        if (strcmp(CATALOG[i].sku, sku) == 0) return product_to_val(&CATALOG[i]);
    }
    return NULL;
}

static int cmp_by_name(const void *a, const void *b) {
    const TeaProduct *pa = *(const TeaProduct *const *)a;
    const TeaProduct *pb = *(const TeaProduct *const *)b;
    return strcmp(pa->name, pb->name);
}

static int cmp_by_price(const void *a, const void *b) {
    const TeaProduct *pa = *(const TeaProduct *const *)a;
    const TeaProduct *pb = *(const TeaProduct *const *)b;
    return (pa->price > pb->price) - (pa->price < pb->price);
}

LynVal *site_catalog_list(const char *sort, const char *q) {
    const TeaProduct *items[16];
    size_t n = 0;
    for (size_t i = 0; i < CATALOG_LEN; i++) {
        if (contains_ci(CATALOG[i].name, q)) items[n++] = &CATALOG[i];
    }
    if (sort && strcmp(sort, "price") == 0) qsort(items, n, sizeof(items[0]), cmp_by_price);
    else qsort(items, n, sizeof(items[0]), cmp_by_name);

    LynVal *arr = lyn_arr();
    for (size_t i = 0; i < n; i++) {
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "sku", items[i]->sku);
        lyn_obj_set_str(o, "name", items[i]->name);
        lyn_obj_set_int(o, "price", items[i]->price);
        lyn_obj_set_str(o, "priceFormatted", site_money_cents(items[i]->price));
        lyn_obj_set_str(o, "about", items[i]->about);
        lyn_arr_push(arr, o);
    }
    return lyn_p(arr);
}
