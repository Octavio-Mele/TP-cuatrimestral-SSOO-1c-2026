#include <utils/utils.h>
#include <swap/utils.h>

int main(int argc, char *argv[])
{
    char *ip;
    char *puertokm_sv;
    int server_fd;
    int cliente_fd;

    t_log *logger;

    t_config *config;

    // logger
    logger = iniciar_logger("kernel_memory.log", "kmemory");

    // config
    config = iniciar_config("kernel_memory.config");
    ip = config_get_string_value(config, "IP");
    puertokm_sv = config_get_string_value(config, "PUERTOKM_SV");

    // server
    server_fd = iniciar_servidor(logger, puertokm_sv);

    while (true)

    {
        cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)
            continue;

        pthread_t hilo_cliente;
        t_args_cliente *datos = malloc(sizeof(t_args_cliente));
        datos->cliente_fd = cliente_fd;
        datos->logger = logger;

        pthread_create(&hilo_cliente, NULL, atender_cliente, datos);
        pthread_detach(hilo_cliente);
    }

    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}