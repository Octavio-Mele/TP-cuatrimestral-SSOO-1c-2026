#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertokm;
    char *valor;

    int8_t saludo = 1;
    int8_t respuesta = -1;
    t_log *logger;
    t_config *config;
    // logger
    logger = iniciar_logger("swap.log", "swap");
    log_info(logger, "Estamos en swap");
    // config
    config = iniciar_config("swap.config");
    valor = config_get_string_value(config, "CLAVE");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");
    // cliente
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &saludo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "Handshake con kernel memory exitoso!");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    return 0;
}
