#include <utils/utils.h>
#include <utils_scheduler.h>
#include <signal.h>

//-se conecta como cliente al kernel memory
//-levanta un servidor para CPU e IO
//-atiende cada conexion entrante en un hilo separado

int main(int argc, char *argv[])
{
    signal(SIGPIPE, SIG_IGN);
    char *path_config = argv[1];

    // colas
    t_queue *nuevo = queue_create();
    t_queue *listo = queue_create();
    t_list *colas_io = list_create();
    t_list *procesos = list_create();
    t_queue *suspendidos_block = queue_create();
    t_queue *suspendidos_ready = queue_create();
    t_list *bloqueos_activos = list_create();

    int conexion; // socket para conectarse al kernel memory
    char *ip;
    char *puertokm;
    char *puertoks_sv;
    char *algoritmo;
    char **algoritmos_colas;
    char *queue_preemption;
    int quantum;
    int suspension_timeout;

    int server_fd;  // socket servidor
    int cliente_fd; // socket de cliente

    int8_t tipo = KERNEL_SCHEDULER; // identificador de módulo
    int8_t respuesta = -1;
    int8_t cod_operacion;    /// no se usa por ahora (ignorar la warning)
    int8_t respuesta_ok = 0; // idem

    t_log *logger;
    t_config *config;

    // inicialización del logger
    logger = iniciar_logger("kernel_scheduler.log", "kernel Scheduler");

    // config
    config = iniciar_config(path_config);
    ip = config_get_string_value(config, "IP"); // dirección donde estan los demás módulos
    puertokm = config_get_string_value(config, "PUERTOKM");
    puertoks_sv = config_get_string_value(config, "PUERTOKS_SV");
    algoritmo = config_get_string_value(config, "PLANIFICATION_ALGORITHM");
    quantum = config_get_int_value(config, "RR_QUANTUM");
    suspension_timeout = config_get_int_value(config, "SUSPENSION_TIMEOUT");
    algoritmos_colas = config_get_array_value(config, "QUEUES_ALGORITHMS");
    queue_preemption = config_get_string_value(config, "QUEUE_PREEMPTION");

    t_list *colas_ready = list_create();
    int cantidad_colas = 0;

    while (algoritmos_colas[cantidad_colas] != NULL)
    {
        list_add(colas_ready, queue_create());
        cantidad_colas++;
    }

    t_scheduler *scheduler = malloc(sizeof(t_scheduler));

    scheduler->nuevo = nuevo;
    scheduler->listo = listo;
    scheduler->colas_ready = colas_ready;
    scheduler->algoritmos_colas = algoritmos_colas;
    scheduler->cantidad_colas = cantidad_colas;
    scheduler->desalojo_entre_colas = strcmp(queue_preemption, "TRUE") == 0;
    scheduler->procesos = procesos;
    scheduler->mutexes = list_create();
    scheduler->socket_memoria = -1;
    scheduler->colas_io = colas_io;
    inicializar_colas_io(scheduler);
    scheduler->suspendidos_block = suspendidos_block;
    scheduler->suspendidos_ready = suspendidos_ready;
    scheduler->bloqueos_activos = bloqueos_activos;
    scheduler->logger = logger;
    scheduler->algoritmo = algoritmo;
    scheduler->quantum = quantum;
    scheduler->suspension_timeout = suspension_timeout;
    scheduler->siguiente_id_bloqueo = 0;
    scheduler->cpus_conectadas = list_create();
    scheduler->cpus_pendientes_desalojo = 0;
    scheduler->compactando = false;
    scheduler->finalizando_por_bsod = false;


    pthread_mutex_init(&scheduler->mutex_compactacion, NULL);
    pthread_mutex_init(&scheduler->mutex_cpus, NULL);
    pthread_mutex_init(&scheduler->mutex_new, NULL);
    pthread_mutex_init(&scheduler->mutex_ready, NULL);
    pthread_mutex_init(&scheduler->mutex_io, NULL);
    pthread_mutex_init(&scheduler->mutex_susp_block, NULL);
    pthread_mutex_init(&scheduler->mutex_susp_ready, NULL);
    pthread_mutex_init(&scheduler->mutex_bloqueos, NULL);
    pthread_mutex_init(&scheduler->mutex_procesos, NULL);
    pthread_mutex_init(&scheduler->mutex_mutexes, NULL);

    sem_init(&scheduler->sem_new, 0, 0);
    sem_init(&scheduler->sem_desalojo_completo, 0, 0);
    // Si cargan 5 procesos, ese semáforo debería arrancar en 5, o mejor
    // hacer sem_post(&sem_new) cada vez que agregan un PCB a NEW.
    sem_init(&scheduler->sem_ready, 0, 0);
    sem_init(&scheduler->sem_cpu_libre, 0, 0); // arranca en 0: se hace sem_post por cada CPU que se conecta (registrar_cpu)

    // handshake
    conexion = crear_conexion(ip, puertokm);
    scheduler->socket_memoria = conexion;

    send(conexion, &tipo, sizeof(int8_t), 0); //(socket por donde se envia, direccion del dato a enviar, cant d bytes a enviar, 0 = comportamiento estandar)

    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL); //(socket por donde se recibe, direccion de memoria donde se guarda lo recibido, idem, espera hasta recibir la cant pedida)

    if (respuesta == 0)
    {
        log_info(logger, "## Conectado al Kernel Memory");

        for (int i = 2; i < argc; i++)
        {
            t_pcb *pcb = malloc(sizeof(t_pcb));
            pcb->pid = (uint32_t)(i - 2);
            pcb->prioridad = 0; 
            pcb->prioridad_heredada = false;
            pcb->estado = NEW;
            memset(&pcb->registros, 0, sizeof(t_registros));
            pcb->tabla_segmentos = list_create();
            pcb->io_stdin_pendiente = false;
            pcb->io_stdin_datos = NULL;

            enviar_creacion_proceso_a_memoria(conexion, pcb->pid, argv[i]);
            int8_t respuesta_creacion;

            if (recv(conexion, &respuesta_creacion, sizeof(int8_t), MSG_WAITALL) <= 0 ||
                respuesta_creacion != RESP_OK)
            {
                log_error(logger, "## (%u) Kernel Memory no pudo crear el proceso", pcb->pid);
                list_destroy(pcb->tabla_segmentos);
                free(pcb);
                continue;
            }

            pthread_mutex_lock(&scheduler->mutex_procesos);
            list_add(scheduler->procesos, pcb);
            pthread_mutex_unlock(&scheduler->mutex_procesos);

            log_info(logger, "## (%u) Se crea el proceso - Estado: NEW", pcb->pid);

            pthread_mutex_lock(&scheduler->mutex_new);
            queue_push(scheduler->nuevo, pcb);
            pthread_mutex_unlock(&scheduler->mutex_new);

            sem_post(&scheduler->sem_new);
        } // ver
    }
    scheduler->siguiente_pid = (uint32_t)(argc - 2); // los iniciales usan PIDs 0..(argc-3)
    scheduler->socket_memoria_io = crear_conexion(ip, puertokm);
    int8_t tipo_io_conn = KERNEL_SCHEDULER;
    send(scheduler->socket_memoria_io, &tipo_io_conn, sizeof(int8_t), 0);
    int8_t resp_io_conn;
    recv(scheduler->socket_memoria_io, &resp_io_conn, sizeof(int8_t), MSG_WAITALL);
    if (resp_io_conn == 0) {
        log_info(logger, "## Conectado a Kernel Memory (canal IO)");
    } else {
        log_error(logger, "Handshake de canal IO con Kernel Memory fallido.");
    }
    pthread_mutex_init(&scheduler->mutex_memoria_io, NULL);

    pthread_t hilo_monitor_bsod;

    pthread_create(&hilo_monitor_bsod, NULL, monitor_bsod_largo_plazo, scheduler);
    pthread_detach(hilo_monitor_bsod);

    server_fd = iniciar_servidor(logger, puertoks_sv); // inicia el servidor para recibir conexiones de CPU e IO

    pthread_t hilo_largo_plazo;
    pthread_t hilo_corto_plazo;
    pthread_create(&hilo_largo_plazo, NULL, planificador_largo_plazo, scheduler);
    pthread_create(&hilo_corto_plazo, NULL, planificador_corto_plazo, scheduler);
    pthread_detach(hilo_largo_plazo);
    pthread_detach(hilo_corto_plazo);

    while (true) // se mantiene escuchando
    {
        cliente_fd = esperar_cliente(logger, server_fd);

        if (cliente_fd == -1)
            continue; // en caso de error, se corta aca

        pthread_t hilo_cliente; // identificador del hilo
        t_args_cliente_scheduler *datos = malloc(sizeof(t_args_cliente_scheduler));
        datos->cliente_fd = cliente_fd;
        datos->logger = logger;
        datos->scheduler = scheduler;

        pthread_create(&hilo_cliente, NULL, atender_cliente_scheduler, datos); // crea el hilo (identificador, atributos por efecto, funcion q ejecuta, datos q recibe la funcion)
        pthread_detach(hilo_cliente);                                          // para q cuando termine sus recursos se liberen solos.
    }

    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}
