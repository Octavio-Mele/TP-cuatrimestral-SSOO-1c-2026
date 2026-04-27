#include <utils/utils.h>

int main(int argc, char *argv[])
{
    char *id_cpu = argv[2]; //extrae el id de CPU (se espera por ej: ./bin/cpu cpu.config 1)
    int32_t id_cpu_int = atoi(id_cpu);//convierte la id a entero
    char nombre_log[50];//nombre de archivo log de la nueva cpu
    int conexion;
    char *ip;
    char *puertoKs;
    char *puertoMs;
    char *puertoKm;
    

    int8_t tipo = CPU;
    int8_t respuesta = -1;

    t_log *logger;
    t_config *config;

    // logger
    sprintf(nombre_log,"cpu(%s).log",id_cpu);//arma el nombre del log sumando la id
    logger = iniciar_logger(nombre_log, "cpu");
    

    // config
    config = iniciar_config("cpu.config");
    ip = config_get_string_value(config, "IP");
    puertoKm = config_get_string_value(config, "PUERTOKM");
    puertoKs = config_get_string_value(config, "PUERTOKS");
    puertoMs = config_get_string_value(config, "PUERTOMS");

    ////////////////////////Conexion y handshake con Kernel Memory////////////////////////
    conexion = crear_conexion(ip, puertoKm);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    ////////////////////////Conexion y handshake con Memory Stick////////////////////////
    conexion = crear_conexion(ip, puertoMs);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Memory Stick");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //////////////////////Conexion y handshake con Kernel Scheduler//////////////////////
    conexion = crear_conexion(ip, puertoKs);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Scheduler");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    config_destroy(config);
    log_destroy(logger);
    return 0;
}
