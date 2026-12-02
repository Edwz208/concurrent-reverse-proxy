// #include "load_balancer.h"
#include "http.h"
// #include "health_check.h"
#include "backend_registry.h"

int main() {
    add_backends_from_config("config/backends.conf");
}

