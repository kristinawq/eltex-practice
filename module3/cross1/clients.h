#ifndef CLIENTS_H
#define CLIENTS_H

#include <stddef.h>
#include <netinet/in.h>

struct client_node {
    struct sockaddr_in  addr;
    unsigned long       count;
    struct client_node *next;
};

struct client_list {
    struct client_node *head;
    size_t              size;
};

void clients_init(struct client_list *list);

struct client_node *clients_find(const struct client_list *list,
                                 const struct sockaddr_in *addr);

unsigned long clients_next_number(struct client_list *list,
                                  const struct sockaddr_in *addr);

int clients_remove(struct client_list *list, const struct sockaddr_in *addr);

void clients_free(struct client_list *list);

#endif
