#ifndef REGISTRY_H
#define REGISTRY_H

#include <stddef.h>
#include <sys/types.h>

struct driver_node {
    pid_t               pid;
    int                 fd;
    struct driver_node *next;
};

struct registry {
    struct driver_node *head;
    size_t              size;
};

void registry_init(struct registry *reg);
int registry_add(struct registry *reg, pid_t pid, int fd);
struct driver_node *registry_find(const struct registry *reg, pid_t pid);
int registry_remove(struct registry *reg, pid_t pid);
void registry_free(struct registry *reg);

#endif
