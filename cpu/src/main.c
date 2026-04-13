#include <utils/utils.h>

int main(int argc, char *argv[])
{
    int conexion;
    char *ip;
    char *puertoKs;
    char *puertoMs;
    char *puertoKm;
    char *valor;

    int8_t saludo = 1;
    int8_t respuesta = -1;
    t_log *logger;
    t_config *config;

    // logger
    logger = iniciar_logger("cpu.log", "cpu");
    log_info(logger, "Estamos en cpu");

    // config
    config = iniciar_config("cpu.config");
    valor = config_get_string_value(config, "CLAVE");
    ip = config_get_string_value(config, "IP");
    puertoKm = config_get_string_value(config, "PUERTOKM");
    puertoKs = config_get_string_value(config, "PUERTOKS");
    puertoMs = config_get_string_value(config, "PUERTOMS");

    ////////////////////////Conexion y handshake con Kernel Memory////////////////////////
    conexion = crear_conexion(ip, puertoKm);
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
    ////////////////////////Conexion y handshake con Memory Stick////////////////////////
    conexion = crear_conexion(ip, puertoMs);
    send(conexion, &saludo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "Handshake con memory stick exitoso!");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //////////////////////Conexion y handshake con Kernel Scheduler//////////////////////
    conexion = crear_conexion(ip, puertoKs);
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
