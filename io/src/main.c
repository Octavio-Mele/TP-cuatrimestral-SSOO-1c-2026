#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertoks;

    int8_t saludo = IO;
    int8_t respuesta = -1;
    t_log *logger;
    t_config *config;

    char *tipo_io_arg = argv[2]; // lee el tipo de IO
    int8_t tipo_io;

    // logger
    logger = iniciar_logger("io.log", "io");

    if (strcmp(tipo_io_arg, "STDIN") == 0) // lo pasa a string
    {
        tipo_io = TIPO_IO_STDIN;
    }
    else if (strcmp(tipo_io_arg, "STDOUT") == 0)
    {
        tipo_io = TIPO_IO_STDOUT;
    }
    else if (strcmp(tipo_io_arg, "SLEEP") == 0)
    {
        tipo_io = TIPO_IO_SLEEP;
    }
    else
    {
        log_error(logger, "Tipo de IO invalido: %s", tipo_io_arg);
        return 1;
    }
    // config
    config = iniciar_config(argv[1]);
    ip = config_get_string_value(config, "IP");
    puertoks = config_get_string_value(config, "PUERTOKS");

    // cliente
    conexion = crear_conexion(ip, puertoks);
    send(conexion, &saludo, sizeof(int8_t), 0);
    send(conexion, &tipo_io, sizeof(int8_t), 0); // envia tmb tipo de IO
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);

    if (respuesta != 0)
    {
        log_error(logger, "Handshake fallido con Kernel Scheduler");
        return 1;
    }
    
    while (true)
    {
        if (!atender_solicitud_io(conexion, logger))
        {
            log_error(logger, "Se perdió la conexión con el Kernel Scheduler. Saliendo...");
            break;
        }
    }

    config_destroy(config);
    log_destroy(logger);
    return 0;
}
