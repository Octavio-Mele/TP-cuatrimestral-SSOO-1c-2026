#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion; //socket q se usa para conectarse como cliente
    char *ip; //dirección del kernel memory
    char *puertokm;//puerto donde el kernel memory escucha conexiones

    int8_t saludo = SWAP;
    int8_t respuesta = -1;
    t_log *logger;
    t_config *config;

    // logger
    logger = iniciar_logger("swap.log", "swap");

    // config
    config = iniciar_config("swap.config");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");

    // cliente
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &saludo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    return 0;
}
