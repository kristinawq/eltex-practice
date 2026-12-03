#ifndef CLIENT_TABLE_H
#define CLIENT_TABLE_H

#include <stddef.h>
#include <stdint.h>

#define CT_INITIAL_BUCKETS  16
#define CT_MAX_CLIENTS      100000


typedef struct CtEntry {
    uint32_t ip;                 
    uint16_t port;             
    unsigned long counter;
    struct CtEntry *next;      
} CtEntry;

typedef struct {
    CtEntry **buckets;
    size_t nbuckets;         
    size_t count;
} ClientTable;

int ct_init(ClientTable *t);
void ct_free(ClientTable *t);


int ct_next_number(ClientTable *t, uint32_t ip, uint16_t port, unsigned long *number);

int ct_remove(ClientTable *t, uint32_t ip, uint16_t port);

unsigned long ct_peek(const ClientTable *t, uint32_t ip, uint16_t port);
size_t ct_count(const ClientTable *t);

#endif
