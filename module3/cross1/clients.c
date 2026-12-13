#include <stdlib.h>

#include "clients.h"

static int same_client(const struct sockaddr_in *a, const struct sockaddr_in *b)
{
    return a->sin_addr.s_addr == b->sin_addr.s_addr &&
           a->sin_port == b->sin_port;
}

void clients_init(struct client_list *list)
{
    list->head = NULL;
    list->size = 0;
}

struct client_node *clients_find(const struct client_list *list,
                                 const struct sockaddr_in *addr)
{
    for (struct client_node *cur = list->head; cur != NULL; cur = cur->next) {
        if (same_client(&cur->addr, addr))
            return cur;
    }
    return NULL;
}

unsigned long clients_next_number(struct client_list *list,
                                  const struct sockaddr_in *addr)
{
    struct client_node *node = clients_find(list, addr);

    if (node == NULL) {
        node = malloc(sizeof(*node));
        if (node == NULL)
            return 0;
        node->addr  = *addr;
        node->count = 0;
        node->next  = list->head;
        list->head  = node;
        list->size++;
    }

    return ++node->count;
}

int clients_remove(struct client_list *list, const struct sockaddr_in *addr)
{
    struct client_node **link = &list->head;

    while (*link != NULL) {
        struct client_node *cur = *link;
        if (same_client(&cur->addr, addr)) {
            *link = cur->next;
            free(cur);
            list->size--;
            return 1;
        }
        link = &cur->next;
    }
    return 0;
}

void clients_free(struct client_list *list)
{
    struct client_node *cur = list->head;

    while (cur != NULL) {
        struct client_node *next = cur->next;
        free(cur);
        cur = next;
    }
    clients_init(list);
}
