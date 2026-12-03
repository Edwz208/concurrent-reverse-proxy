#ifndef LOAD_BALANCER_H
#define LOAD_BALANCER_H

#include "backend_registry.h"

Backend *select_backend(Backend *head);

#endif