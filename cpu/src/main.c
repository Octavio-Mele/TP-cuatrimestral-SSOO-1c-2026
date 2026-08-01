#include "utils_cpu.h"

int main(int argc, char *argv[])
{
    char *id_cpu = argv[2];                    // extrae el id de CPU (se espera por ej: ./bin/cpu cpu.config 1)
    int32_t id_cpu_int = atoi(id_cpu);         // convierte la id a entero
    char nombre_log[50];                       // nombre de archivo log de la nueva cpu
    int conexion_km, conexion_ms, conexion_ks; // Sockets separados para tener referencia distinta a cada uno y no pisarlos
    char *puertoKs;
    char *puertoMs;
    char *puertoKm;
    char *ip_km;
    char *ip_ks;
    uint32_t tam_max_segmento;

    int op_code;
    t_registros mis_registros;
    uint32_t pid_actual;

    int8_t tipo = CPU;
    int8_t respuesta = -1;

    t_log *logger;
    t_config *config;

    // logger
    sprintf(nombre_log, "cpu(%s).log", id_cpu); // arma el nombre del log sumando la id
    logger = iniciar_logger(nombre_log, "cpu");

    // config
    config = iniciar_config("cpu.config");
    ip_km = config_get_string_value(config, "IP_KM");
    ip_ks = config_get_string_value(config, "IP_KS");    
    puertoKm = config_get_string_value(config, "PUERTOKM");
    puertoKs = config_get_string_value(config, "PUERTOKS");
    puertoMs = config_get_string_value(config, "PUERTOMS");
    tam_max_segmento = (uint32_t)config_get_int_value(config, "TAM_MAX_SEGMENTO");

    //-----------------------Conexion y handshake con Kernel Memory-----------------------//
    conexion_km = crear_conexion(ip_km, puertoKm);
    send(conexion_km, &tipo, sizeof(int8_t), 0);
    send(conexion_km, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion_km, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //-----------------------Conexion y handshake con Memory Stick-----------------------//
    t_list *conexiones_sticks = list_create();
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Memory Stick");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //-----------------------Conexion y handshake con Kernel Scheduler-----------------------//
    conexion_ks = crear_conexion(ip_ks, puertoKs);
    send(conexion_ks, &tipo, sizeof(int8_t), 0);
    send(conexion_ks, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion_ks, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Scheduler");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    t_list *tabla_segmentos = list_create();
    log_info(logger, "## CPU lista. Esperando procesos del Kernel Scheduler...");
    while (1)
    {
        // La CPU espera la recepción de un op_code de parte del Kernel
        op_code = recibir_operacion(conexion_ks);

        if (op_code == -1)
        {
            log_error(logger, "Se perdió la conexión con el Kernel Scheduler. Saliendo...");
            break;
        }
        if (op_code == DESPACHAR_PROCESO)
        {
            t_list *valores = recibir_paquete(conexion_ks);

            uint32_t *pid_recibido = list_get(valores, 0);
            t_registros *registros_recibidos = list_get(valores, 1);

            pid_actual = *pid_recibido;
            mis_registros = *registros_recibidos;

            log_info(logger, "## Proceso recibido. Comenzando ejecución de PID: %u", pid_actual);

            // Limpiamos los segmentos del proceso anterior (si hubo) antes de pedir los nuevos
            list_destroy_and_destroy_elements(tabla_segmentos, free);
            tabla_segmentos = list_create();
            solicitar_contexto_memoria(conexion_km, pid_actual, tabla_segmentos, logger);

            // Ejecutar el proceso
            ejecutar_proceso(conexion_km, conexion_ks, &conexiones_sticks, id_cpu_int, &mis_registros, pid_actual, tam_max_segmento, tabla_segmentos, logger);

            log_info(logger, "## Ciclo de ejecución finalizado para PID: %u. Volviendo a esperar...", pid_actual);
            list_destroy_and_destroy_elements(valores, free);
        }
    }
    list_destroy_and_destroy_elements(tabla_segmentos, free);  
    list_destroy_and_destroy_elements(conexiones_sticks, free); 

    config_destroy(config);
    log_destroy(logger);
    return 0;
}
