#include <utils/utils.h>
#include <utils_scheduler.h>

//-se conecta como cliente al kernel memory
//-levanta un servidor para CPU e IO
//-atiende cada conexion entrante en un hilo separado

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

    int conexion; //socket para conectarse al kernel memory
    char *ip;
    char *puertokm;
    char *puertoks_sv;

    int server_fd;//socket servidor
    int cliente_fd;//socket de cliente 

    int8_t tipo = KERNEL_SCHEDULER; //identificador de módulo
    int8_t respuesta = -1;
    int8_t cod_operacion; ///no se usa por ahora (ignorar la warning)
    int8_t respuesta_ok = 0; //idem

    t_log *logger;
    t_config *config;

    // inicialización del logger
    logger = iniciar_logger("kernel_scheduler.log", "kernel Scheduler");
    planificador_largo_plazo(nuevo, listo, logger);
    
    // config
    config = iniciar_config("kernel_scheduler.config");
    ip = config_get_string_value(config, "IP"); //dirección donde estan los demás módulos
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoks_sv = config_get_string_value(config, "PUERTOKS_SV");

    // handshake
    conexion = crear_conexion(ip, puertokm);

    send(conexion, &tipo, sizeof(int8_t), 0); //(socket por donde se envia, direccion del dato a enviar, cant d bytes a enviar, 0 = comportamiento estandar)

    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);//(socket por donde se recibe, direccion de memoria donde se guarda lo recibido, idem, espera hasta recibir la cant pedida)

    if (respuesta == 0)
    {
        log_info(logger, "## Conectado al Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    server_fd = iniciar_servidor(logger, puertoks_sv); //inicia el servidor para recibir conexiones de CPU e IO

    while(true) //se mantiene escuchando
    {
        cliente_fd = esperar_cliente(logger, server_fd);

        if (cliente_fd == -1)continue; //en caso de error, se corta aca

        pthread_t hilo_cliente; //identificador del hilo 
        t_args_cliente* datos = malloc(sizeof(t_args_cliente));//se reserva memoria (no puede ser local pq el while sigue y se podrian pisar datos)
        datos->cliente_fd = cliente_fd;
        datos->logger = logger;

        pthread_create(&hilo_cliente, NULL, atender_cliente, datos); //crea el hilo (identificador, atributos por efecto, funcion q ejecuta, datos q recibe la funcion)
        pthread_detach(hilo_cliente);//para q cuando termine sus recursos se liberen solos.
    }
    
    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}
