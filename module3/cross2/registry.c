#include <stdlib.h>
#include <unistd.h>

#include "registry.h"

void registry_init(struct registry *reg)
{
    reg->head = NULL;
    reg->size = 0;
}

int registry_add(struct registry *reg, pid_t pid, int fd)
{
    struct driver_node *node = malloc(sizeof(*node));
    if (node == NULL)
        return -1;

    node->pid = pid;
    node->fd = fd;
    node->next = NULL;

    struct driver_node **link = &reg->head;
    while (*link != NULL)
        link = &(*link)->next;
    *link = node;

    reg->size++;
    return 0;
}

struct driver_node *registry_find(const struct registry *reg, pid_t pid)
{
    for (struct driver_node *cur = reg->head; cur != NULL; cur = cur->next) {
        if (cur->pid == pid)
            return cur;
    }
    return NULL;
}

int registry_remove(struct registry *reg, pid_t pid)
{
    struct driver_node **link = &reg->head;

    while (*link != NULL) {
        struct driver_node *cur = *link;
        if (cur->pid == pid) {
            *link = cur->next;
            close(cur->fd);
            free(cur);
            reg->size--;
            return 1;
        }
        link = &cur->next;
    }
    return 0;
}

void registry_free(struct registry *reg)
{
    struct driver_node *cur = reg->head;

    while (cur != NULL) {
        struct driver_node *next = cur->next;
        close(cur->fd);
        free(cur);
        cur = next;
    }
    registry_init(reg);
}
