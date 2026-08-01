#include <utils/utils.h>

void *espacio_memoria = NULL;
int delay_memoria = 0;

void *atender_cpu_en_stick(void *arg);

int main(int argc, char *argv[])
{
    // Argumentos de terminal (config, id, tamaño)
    char *path_config = argv[1];
    uint32_t tamanio_memoria = (uint32_t)atoi(argv[2]);

    int conexion;
    char *ip_ms;
    char *ip_km;
    char *puertokm;
    char *puertoms_sv;
    int server_fd;
    int cliente_fd;
    int id_ms_int;

    int8_t tipo = MEMORY_STICK;
    int8_t respuesta = -1;
    int8_t cod_operacion;
    int8_t respuesta_ok = 0;

    t_log *logger;
    t_config *config;
    char nombre_log[50];

    // config
    config = iniciar_config(path_config);
    ip_ms = config_get_string_value(config, "IP_MS");
    ip_km = config_get_string_value(config, "IP_KM");
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoms_sv = config_get_string_value(config, "PUERTOMS_SV");
    id_ms_int = config_get_int_value(config, "ID");

    // logger
    sprintf(nombre_log, "memory_stick(%d).log", id_ms_int);
    logger = iniciar_logger(nombre_log, "Memory Stick");

    delay_memoria = config_get_int_value(config, "MEMORY_DELAY");

    //-----------------------Reserva de Memoria-----------------------//
    espacio_memoria = malloc(tamanio_memoria);
    if (espacio_memoria == NULL)
    {
        log_error(logger, "No se pudo reservar el espacio de memoria física.");
        config_destroy(config);
        log_destroy(logger);
        return EXIT_FAILURE;
    }
    memset(espacio_memoria, 0, tamanio_memoria);
    log_info(logger, "Memoria física inicializada correctamente con un tamaño de %u bytes.", tamanio_memoria);

    // cliente
    // cliente
    conexion = crear_conexion(ip_km, puertokm);

if (conexion == -1)
{
    log_error(
        logger,
        "No se pudo conectar a Kernel Memory en %s:%s",
        ip_km,
        puertokm
    );

    free(espacio_memoria);
    config_destroy(config);
    log_destroy(logger);
    return EXIT_FAILURE;
}
    int32_t puerto_cpu_int = atoi(puertoms_sv);

    char ip_buffer[16] = {0};
    strncpy(ip_buffer, ip_ms, sizeof(ip_buffer) - 1);

    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_ms_int, sizeof(int32_t), 0);
    send(conexion, &tamanio_memoria, sizeof(uint32_t), 0);
    send(conexion, &puerto_cpu_int, sizeof(int32_t), 0);
    send(conexion, ip_buffer, sizeof(ip_buffer), 0); 

    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");

        pthread_t hilo_kernel_memory;
        t_args_cliente *datos_km = malloc(sizeof(t_args_cliente));
        datos_km->cliente_fd = conexion;
        datos_km->logger = logger;

        pthread_create(&hilo_kernel_memory, NULL, atender_cpu_en_stick, datos_km);
        pthread_detach(hilo_kernel_memory);
    }
    else
    {
        log_error(logger, "Handshake fallido.");
        free(espacio_memoria);
        config_destroy(config);
        log_destroy(logger);
        return EXIT_FAILURE;
    }
    // server para escucha de CPUs
    server_fd = iniciar_servidor(logger, puertoms_sv);

    while (true)
    {
        int cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)
            continue;

        int8_t tipo_cliente;
        int32_t id_cpu_cliente;
        recv(cliente_fd, &tipo_cliente, sizeof(int8_t), MSG_WAITALL);
        recv(cliente_fd, &id_cpu_cliente, sizeof(int32_t), MSG_WAITALL);

        if (tipo_cliente == CPU)
        {
            log_info(logger, "## CPU %d Conectada", id_cpu_cliente);

            int8_t handshake_ok = 0;
            send(cliente_fd, &handshake_ok, sizeof(int8_t), 0);

            pthread_t hilo_cliente;
            t_args_cliente *datos = malloc(sizeof(t_args_cliente));
            datos->cliente_fd = cliente_fd;
            datos->logger = logger;

            pthread_create(&hilo_cliente, NULL, atender_cpu_en_stick, datos);
            pthread_detach(hilo_cliente);
        }
        else
        {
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

void *atender_cpu_en_stick(void *arg)
{
    t_args_cliente *datos = (t_args_cliente *)arg;
    int socket_cpu = datos->cliente_fd;
    t_log *logger_internal = datos->logger;

    free(datos);

    bool continuar = true;
    while (continuar)
    {
        int cod_op = recibir_operacion(socket_cpu);

        if (cod_op == -1)
        {
            log_info(logger_internal, "CPU desconectada del socket %d.", socket_cpu);
            continuar = false;
            break;
        }

        switch (cod_op)
        {
        case LECTURA: // Cuando la CPU ejecuta un MOV_IN
        {
            t_list *paquete_recibido = recibir_paquete(socket_cpu);
            uint32_t *dir_fisica = list_get(paquete_recibido, 0);
            int *tamanio_a_leer = list_get(paquete_recibido, 1);

            // Retardo para simular el acceso al hardware físico
            usleep(delay_memoria * 1000);

            log_info(logger_internal, "## Lectura de %d bytes", *tamanio_a_leer);

            void *posicion_lectura = espacio_memoria + (*dir_fisica);

            // Paquete de respuesta a la cpu
            t_paquete *respuesta = crear_paquete(LECTURA);
            agregar_a_paquete(respuesta, posicion_lectura, *tamanio_a_leer);

            enviar_paquete(respuesta, socket_cpu);

            eliminar_paquete(respuesta);

            list_destroy_and_destroy_elements(paquete_recibido, free);
        }
        break;

        case ESCRITURA: // Cuando la CPU ejecuta un MOV_OUT
        {
            t_list *paquete_recibido = recibir_paquete(socket_cpu);

            uint32_t *dir_fisica = list_get(paquete_recibido, 0);
            int *tamanio_a_escribir = list_get(paquete_recibido, 1);
            void *valor_a_escribir = list_get(paquete_recibido, 2);

            // retardo para simular el acceso al hardware físico
            usleep(delay_memoria * 1000);

            log_info(logger_internal, "## Escritura de %d bytes", *tamanio_a_escribir);

            void *posicion_escritura = espacio_memoria + (*dir_fisica);
            memcpy(posicion_escritura, valor_a_escribir, *tamanio_a_escribir);

            int32_t confirmacion = ESCRITURA;
            send(socket_cpu, &confirmacion, sizeof(int32_t), 0);
            list_destroy_and_destroy_elements(paquete_recibido, free);
        }
        break;

        default:
            log_error(logger_internal, "Operación desconocida (%d) en el Memory Stick.", cod_op);
            break;
        }
    }

    close(socket_cpu);
    return NULL;
}
