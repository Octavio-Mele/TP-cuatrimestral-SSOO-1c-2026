#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertokm;
    char *puertoks_sv;
    char *valor; // por ahora no es necesario
    int server_fd;
    int cliente_fd;

    int8_t saludo = 1;
    int8_t respuesta = -1;
    int8_t cod_operacion;
    int8_t respuesta_ok = 0;

    t_log *logger;
    t_config *config;

    // logger
    logger = iniciar_logger("kernel_scheduler.log", "kernel Scheduler");
    log_info(logger, "Estamos en kernel scheduler");
    // config
    config = iniciar_config("kernel_scheduler.config");
    valor = config_get_string_value(config, "CLAVE");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoks_sv = config_get_string_value(config, "PUERTOKS_SV");
    // handshake
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &saludo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "Handshake con Memoria exitoso!");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    server_fd = iniciar_servidor(logger, puertoks_sv);

    // pusimos un for de placeholder como para testear los handshakes entre los modulos, deberiamos cambiar??????
    for (int i = 0; i < 2; i++)
    {
        cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd != -1)
        {
            log_info(logger, "Ya puedo hablar con el cliente en el socket %d", cliente_fd);
        }
        int bytes = recv(cliente_fd, &cod_operacion, sizeof(int8_t), MSG_WAITALL);
        if (bytes <= 0)
        {
            log_error(logger, "El cliente se desconectó antes de saludar.");
        }
        else if (cod_operacion == 1)
        {
            log_info(logger, "Se conectó un cliente Enviando confirmación...");
            send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        }
    }
    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}
