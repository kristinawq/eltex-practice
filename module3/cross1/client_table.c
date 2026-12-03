#include "client_table.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* FNV-1a по байтам ключа (ip + port). */
static uint32_t hash_key(uint32_t ip, uint16_t port)
{
    unsigned char key[6];
    uint32_t h = 2166136261u;

    memcpy(key, &ip, 4);
    key[4] = (unsigned char)(port >> 8);
    key[5] = (unsigned char)port;
    for (size_t i = 0; i < sizeof key; i++) {
        h ^= key[i];
        h *= 16777619u;
    }
    return h;
}

static size_t bucket_of(const ClientTable *t, uint32_t ip, uint16_t port)
{
    return hash_key(ip, port) & (t->nbuckets - 1);
}

int ct_init(ClientTable *t)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    t->buckets = calloc(CT_INITIAL_BUCKETS, sizeof *t->buckets);
    t->nbuckets = t->buckets != NULL ? CT_INITIAL_BUCKETS : 0;
    t->count = 0;
    return t->buckets != NULL ? 0 : -1;
}

void ct_free(ClientTable *t)
{
    if (t == NULL || t->buckets == NULL)
        return;
    for (size_t i = 0; i < t->nbuckets; i++) {
        CtEntry *e = t->buckets[i];

        while (e != NULL) {
            CtEntry *next = e->next;

            free(e);
            e = next;
        }
    }
    free(t->buckets);
    t->buckets = NULL;
    t->nbuckets = 0;
    t->count = 0;
}

static CtEntry *find(const ClientTable *t, uint32_t ip, uint16_t port)
{
    for (CtEntry *e = t->buckets[bucket_of(t, ip, port)]; e != NULL; e = e->next) {
        if (e->ip == ip && e->port == port)
            return e;
    }
    return NULL;
}

/* Удваивает число корзин. Узлы не копируются, а перевешиваются; память нужна только
   под новый массив, поэтому при неудаче таблица остаётся прежней. */
static int grow(ClientTable *t)
{
    size_t new_n = t->nbuckets * 2;
    CtEntry **fresh = calloc(new_n, sizeof *fresh);

    if (fresh == NULL)
        return -1;
    for (size_t i = 0; i < t->nbuckets; i++) {
        CtEntry *e = t->buckets[i];

        while (e != NULL) {
            CtEntry *next = e->next;
            size_t b = hash_key(e->ip, e->port) & (new_n - 1);

            e->next = fresh[b];
            fresh[b] = e;
            e = next;
        }
    }
    free(t->buckets);
    t->buckets = fresh;
    t->nbuckets = new_n;
    return 0;
}

int ct_next_number(ClientTable *t, uint32_t ip, uint16_t port, unsigned long *number)
{
    CtEntry *e;

    if (t == NULL || t->buckets == NULL || number == NULL) {
        errno = EINVAL;
        return -1;
    }
    e = find(t, ip, port);
    if (e == NULL) {
        size_t b;

        if (t->count >= CT_MAX_CLIENTS) {
            errno = ENOSPC;
            return -1;
        }
        if (t->count + 1 > t->nbuckets / 4 * 3 && grow(t) < 0 && t->count >= t->nbuckets)
            return -1;                      /* без роста можно жить, пока цепочки короткие */
        e = calloc(1, sizeof *e);
        if (e == NULL)
            return -1;
        e->ip = ip;
        e->port = port;
        b = bucket_of(t, ip, port);
        e->next = t->buckets[b];
        t->buckets[b] = e;
        t->count++;
    }
    e->counter++;
    *number = e->counter;
    return 0;
}

int ct_remove(ClientTable *t, uint32_t ip, uint16_t port)
{
    CtEntry **link;

    if (t == NULL || t->buckets == NULL)
        return 0;
    /* link — адрес указателя, ведущего на текущий узел (корзина или поле next предыдущего).
       Так удаление первого и остальных узлов выглядит одинаково. */
    for (link = &t->buckets[bucket_of(t, ip, port)]; *link != NULL; link = &(*link)->next) {
        if ((*link)->ip == ip && (*link)->port == port) {
            CtEntry *dead = *link;

            *link = dead->next;
            free(dead);
            t->count--;
            return 1;
        }
    }
    return 0;
}

unsigned long ct_peek(const ClientTable *t, uint32_t ip, uint16_t port)
{
    const CtEntry *e;

    if (t == NULL || t->buckets == NULL)
        return 0;
    e = find(t, ip, port);
    return e != NULL ? e->counter : 0;
}

size_t ct_count(const ClientTable *t)
{
    return t != NULL ? t->count : 0;
}
