#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertoks;
    char *valor;

    int8_t saludo = 1;
    int8_t respuesta = -1;
    t_log *logger;
    t_config *config;
    // logger
    logger = iniciar_logger("io.log", "io");
    log_info(logger, "Estamos en io");
    // config
    config = iniciar_config("io.config");
    valor = config_get_string_value(config, "CLAVE");
    ip = config_get_string_value(config, "IP");
    puertoks = config_get_string_value(config, "PUERTOKS");
    // cliente
    conexion = crear_conexion(ip, puertoks);
    send(conexion, &saludo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);

    if (respuesta == 0)
    {
        log_info(logger, "Handshake con kernel scheduler exitoso!");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    config_destroy(config);
    log_destroy(logger);
    return 0;
}
