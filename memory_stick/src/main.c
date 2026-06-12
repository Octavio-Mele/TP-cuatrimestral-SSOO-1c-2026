#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertokm;
    char *puertoms_sv;
    int server_fd;
    int cliente_fd;

    int8_t tipo = MEMORY_STICK;
    int8_t respuesta = -1;
    int8_t cod_operacion;
    int8_t respuesta_ok = 0;

    t_log *logger;
    t_config *config;

    // logger
    logger = iniciar_logger("memory_stick.log", "Memory Stick");

    // config
    config = iniciar_config("memory_stick.config");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoms_sv = config_get_string_value(config, "PUERTOMS_SV");
    
    // cliente
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &tipo, sizeof(int8_t), 0);
    uint32_t tamanio_memoria = 0;
    send(conexion, &tamanio_memoria, sizeof(uint32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    // server
    server_fd = iniciar_servidor(logger, puertoms_sv);

    while (true)
    {
        int cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)continue;

        pthread_t hilo_cliente;
        t_args_cliente* datos = malloc(sizeof(t_args_cliente));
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
