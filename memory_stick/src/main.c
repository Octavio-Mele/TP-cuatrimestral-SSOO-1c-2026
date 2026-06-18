#include <utils/utils.h>

void* espacio_memoria = NULL;
int delay_memoria = 0;

void* atender_cpu_en_stick(void* arg);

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
    sprintf(nombre_log, "memory_stick(%s).log", id_ms);
    logger = iniciar_logger(nombre_log, "Memory Stick");

    // config
    config = iniciar_config("memory_stick.config");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoms_sv = config_get_string_value(config, "PUERTOMS_SV");

    delay_memoria = config_get_int_value(config, "MEMORY_DELAY");


    //-----------------------Reserva de Memoria-----------------------//
    espacio_memoria = malloc(tamanio_memoria);
    if (espacio_memoria == NULL) {
        log_error(logger, "No se pudo reservar el espacio de memoria física.");
        config_destroy(config);
        log_destroy(logger);
        return EXIT_FAILURE;
    }
    memset(espacio_memoria, 0, tamanio_memoria); 
    log_info(logger, "Memoria física inicializada correctamente con un tamaño de %u bytes.", tamanio_memoria);


    // cliente
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_ms_int, sizeof(int32_t), 0);
    //uint32_t tamanio_memoria = 0;
    send(conexion, &tamanio_memoria, sizeof(uint32_t), 0);

    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    } else {
        log_error(logger, "Handshake fallido.");
        free(espacio_memoria);
        config_destroy(config);
        log_destroy(logger);
        return EXIT_FAILURE;
    }

    // server
    server_fd = iniciar_servidor(logger, puertoms_sv);

    while (true)
    {
        int cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)continue;

        int8_t tipo_cliente;
        int32_t id_cpu_cliente;
        recv(cliente_fd, &tipo_cliente, sizeof(int8_t), MSG_WAITALL);
        recv(cliente_fd, &id_cpu_cliente, sizeof(int32_t), MSG_WAITALL);

        if(tipo_cliente == CPU) {
            log_info(logger, "## CPU %d Conectada", id_cpu_cliente);

            int8_t handshake_ok = 0;
            send(cliente_fd, &handshake_ok, sizeof(int8_t), 0);

            pthread_t hilo_cliente;
            t_args_cliente* datos = malloc(sizeof(t_args_cliente));
            datos->cliente_fd = cliente_fd;
            datos->logger = logger;

            pthread_create(&hilo_cliente, NULL, atender_cpu_en_stick, datos);
            pthread_detach(hilo_cliente);

        } else {
            log_warning(logger, "Se intentó conectar un módulo no deseado al Stick.");
            close(cliente_fd);
        }
    }
    
    close(cliente_fd);
    close(server_fd);
    free(espacio_memoria);
    config_destroy(config);
    log_destroy(logger);

    return 0;
}

void* atender_cpu_en_stick(void* arg) {
    t_args_cliente* datos = (t_args_cliente*) arg;
    int socket_cpu = datos->cliente_fd;
    t_log* logger_internal = datos->logger;

    bool continuar = true;
    while (continuar) {
        int cod_op = recibir_operacion(socket_cpu);

        if (cod_op == -1) {
            log_info(logger_internal, "CPU desconectada del socket %d.", socket_cpu);
            continuar = false;
            break;
        }

        switch (cod_op) {
            case LECTURA: // Cuando la CPU ejecuta un MOV_IN
                // TODO: Lógica de lectura
                break;

            case ESCRITURA: // Cuando la CPU ejecuta un MOV_OUT
                // TODO: Lógica de escritura
                break;

            default:
                log_error(logger_internal, "Operación desconocida (%d) en el Memory Stick.", cod_op);
                break;
        }
    }

    close(socket_cpu);
    return NULL;
}
