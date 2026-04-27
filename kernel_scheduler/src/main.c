#include <utils/utils.h>
#include <utils_scheduler.h>

int main(int argc, char *argv[])
{
    //pcb de prueba
    t_pcb* prueba = malloc(sizeof(t_pcb));
    prueba->pid=100;
    prueba->estado = NEW;

    //colas 
    t_queue* nuevo = queue_create();
    t_queue* listo = queue_create();
    queue_push(nuevo,prueba); 


    int conexion;
    char *ip;
    char *puertokm;
    char *puertoks_sv;
    int server_fd;
    int cliente_fd;

    int8_t tipo = KERNEL_SCHEDULER;
    int8_t respuesta = -1;
    int8_t cod_operacion;
    int8_t respuesta_ok = 0;

    t_log *logger;
    t_config *config;

    // logger
    logger = iniciar_logger("kernel_scheduler.log", "kernel Scheduler");
    planificador_largo_plazo(nuevo, listo, logger);
    
    // config
    config = iniciar_config("kernel_scheduler.config");
    ip = config_get_string_value(config, "IP");
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoks_sv = config_get_string_value(config, "PUERTOKS_SV");
    // handshake
    conexion = crear_conexion(ip, puertokm);
    send(conexion, &tipo, sizeof(int8_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado al Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    server_fd = iniciar_servidor(logger, puertoks_sv);

    while(true)
    {
        cliente_fd = esperar_cliente(logger, server_fd);

        if (cliente_fd == -1)continue;

        pthread_t hilo_cliente;
        t_args_cliente* datos = malloc(sizeof(t_args_cliente));
        datos->cliente_fd = cliente_fd;
        datos->logger = logger;

        pthread_create(&hilo_cliente, NULL, atender_cliente, datos);
        pthread_detach(hilo_cliente);


    }
    
    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}
