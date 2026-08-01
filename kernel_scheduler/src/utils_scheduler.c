#include <utils_scheduler.h>

void finalizar_todos_por_bsod(t_scheduler *scheduler)
{
    desalojar_cpus_por_bsod(scheduler);
    pthread_mutex_lock(&scheduler->mutex_procesos);

    for (int i = 0; i < list_size(scheduler->procesos); i++)
    {
        t_pcb *pcb = list_get(scheduler->procesos, i);

        if (pcb->estado == EXIT_STATE)
        {
            continue;
        }

        t_estado estado_anterior = pcb->estado;
        pcb->estado = EXIT_STATE;

        log_info(scheduler->logger,
                 "## (%u) Pasa del estado %s al estado %s",
                 pcb->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb->estado]);
       
       log_info(
            scheduler->logger,
            "## (%u) finalizó su ejecución con motivo de BSOD",
            pcb->pid
        );          
    }

    pthread_mutex_unlock(&scheduler->mutex_procesos);

    log_error(scheduler->logger,
              "## Finaliza el Kernel Scheduler - Motivo: BSOD");

    exit(EXIT_FAILURE);
}

void desalojar_cpus_por_compactacion(t_scheduler *scheduler)
{
    pthread_mutex_lock(&scheduler->mutex_compactacion);
    scheduler->compactando = true;
    pthread_mutex_unlock(&scheduler->mutex_compactacion);

    pthread_mutex_lock(&scheduler->mutex_cpus);

    int ocupadas = 0;
    for (int i = 0; i < list_size(scheduler->cpus_conectadas); i++)
    {
        t_cpu_conectada *cpu = list_get(scheduler->cpus_conectadas, i);
        if (cpu->ocupada)
        {
            ocupadas++;
            int interrupcion = INTERRUPCION;
            send(cpu->fd, &interrupcion, sizeof(int), 0);
        }
    }
    scheduler->cpus_pendientes_desalojo = ocupadas;

    pthread_mutex_unlock(&scheduler->mutex_cpus);

    if (ocupadas == 0)
    {
        return; // no habia nada para desalojar
    }

    for (int i = 0; i < ocupadas; i++)
    {
        sem_wait(&scheduler->sem_desalojo_completo);
    }
}

void desalojar_cpus_por_bsod(t_scheduler *scheduler)
{
    pthread_mutex_lock(&scheduler->mutex_compactacion);
    scheduler->finalizando_por_bsod = true;
    pthread_mutex_unlock(&scheduler->mutex_compactacion);

    pthread_mutex_lock(&scheduler->mutex_cpus);

    for (int i = 0; i < list_size(scheduler->cpus_conectadas); i++)
    {
        t_cpu_conectada *cpu =
            list_get(scheduler->cpus_conectadas, i);

        if (cpu->ocupada)
        {
            int interrupcion = INTERRUPCION;

            send(
                cpu->fd,
                &interrupcion,
                sizeof(int),
                MSG_NOSIGNAL
            );
        }
    }

    pthread_mutex_unlock(&scheduler->mutex_cpus);

    /*
     * En BSOD no se esperan confirmaciones.
     * Una CPU puede estar bloqueada esperando al stick desconectado.
     */
}

void *monitor_bsod_largo_plazo(void *arg)
{
    t_scheduler *scheduler = (t_scheduler *)arg;

    while (true)
    {
        int codigo = recibir_operacion(scheduler->socket_memoria);

        if (codigo == -1)
        {
            log_error(scheduler->logger, "## Se perdio la conexion con Kernel Memory");
            return NULL;
        }
        else if (codigo == MEMORIA_CORRUPTA)
        {
            log_error(scheduler->logger, "## Kernel Memory notifico corrupcion de memoria");
            finalizar_todos_por_bsod(scheduler);
        }
        else if (codigo == COMPACTAR)
        {
            log_info(scheduler->logger, "## Inicio de compactacion");
            desalojar_cpus_por_compactacion(scheduler);

            t_paquete *ok = crear_paquete(DESALOJO_CPUS_OK);
            enviar_paquete(ok, scheduler->socket_memoria);
            eliminar_paquete(ok);
        }
        else if (codigo == COMPACTAR_OK)
        {
            pthread_mutex_lock(&scheduler->mutex_compactacion);
            scheduler->compactando = false;
            pthread_mutex_unlock(&scheduler->mutex_compactacion);

            log_info(scheduler->logger, "## Fin de compactacion");
        }
        else if (codigo == GET_FREE_SPACE) // NUEVO: reutilizado como aviso "hay más memoria disponible"
        {
            intentar_desuspender_procesos(scheduler);
        }
        else
        {
            log_warning(scheduler->logger, "Notificacion desconocida de Kernel Memory: %d", codigo);
        }
    }

    return NULL;
}

void *planificador_largo_plazo(void *arg)
{
    t_scheduler *scheduler = (t_scheduler *)arg;

    while (true)
    {
        sem_wait(&scheduler->sem_new); // espera a q haya al menos uno en new

        pthread_mutex_lock(&scheduler->mutex_new); // bloquea el acceso a NEW
        t_pcb *pcb_a_planificar = queue_pop(scheduler->nuevo);
        pthread_mutex_unlock(&scheduler->mutex_new);

        t_estado estado_anterior = pcb_a_planificar->estado;
        pcb_a_planificar->estado = READY;

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",

                 pcb_a_planificar->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb_a_planificar->estado]);

        pthread_mutex_lock(&scheduler->mutex_ready);
        if (!encolar_ready(scheduler, pcb_a_planificar))
        {
            pthread_mutex_unlock(&scheduler->mutex_ready);
            continue;
        } // esto queda dentro del mutex. El sem_post(&scheduler->sem_ready); queda igual, pero solo se ejecuta si pudo encolarse.
        pthread_mutex_unlock(&scheduler->mutex_ready);

        sem_post(&scheduler->sem_ready); // avisa q hay un proceso disponible en READY
    }

    return NULL;
}
void enviar_proceso_a_cpu(int socket_cpu, t_pcb *pcb)
{
    t_paquete *paquete = crear_paquete(DESPACHAR_PROCESO);

    agregar_a_paquete(paquete, &pcb->pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &pcb->registros, sizeof(t_registros));

    enviar_paquete(paquete, socket_cpu);
    eliminar_paquete(paquete);
}
void *worker_ejecucion_cpu(void *arg)
{
    t_args_ejecucion_cpu *datos = (t_args_ejecucion_cpu *)arg;
    t_scheduler *scheduler = datos->scheduler;
    t_cpu_conectada *cpu = datos->cpu;
    t_pcb *pcb = datos->pcb;

    free(datos);

    char *algoritmo_ejecucion = algoritmo_para_pcb(scheduler, pcb);

    if (strcmp(algoritmo_ejecucion, "FIFO") == 0)
    {
        log_info(scheduler->logger, "## (%u) Ejecutando por FIFO en CPU %d", pcb->pid, cpu->id);
        enviar_proceso_a_cpu(cpu->fd, pcb);

        bool cpu_sigue_conectada = recibir_contexto_cpu(scheduler, pcb, cpu);

        if (cpu_sigue_conectada)
            liberar_cpu(scheduler, cpu);
        else
            desconectar_cpu(scheduler, cpu);
    }
    else if (strcmp(algoritmo_ejecucion, "RR") == 0)
    {
        log_info(scheduler->logger, "## (%u) Ejecutando por RR con quantum %d ms en CPU %d", pcb->pid, scheduler->quantum, cpu->id);

        enviar_proceso_a_cpu(cpu->fd, pcb);

        t_args_quantum *datos_quantum = malloc(sizeof(t_args_quantum));
        datos_quantum->scheduler = scheduler;
        datos_quantum->cpu = cpu;

        pthread_mutex_lock(&scheduler->mutex_cpus);
        datos_quantum->token_ejecucion = cpu->token_ejecucion;
        pthread_mutex_unlock(&scheduler->mutex_cpus);

        datos_quantum->quantum_ms = scheduler->quantum;

        pthread_t hilo_quantum;
        pthread_create(&hilo_quantum, NULL, controlar_fin_quantum, datos_quantum);
        pthread_detach(hilo_quantum);

        bool cpu_sigue_conectada = recibir_contexto_cpu(scheduler, pcb, cpu);

        if (cpu_sigue_conectada)
            liberar_cpu(scheduler, cpu);
        else
            desconectar_cpu(scheduler, cpu);
    }
    else
    {
        log_warning(scheduler->logger, "Algoritmo de corto plazo desconocido: %s", algoritmo_ejecucion);
        liberar_cpu(scheduler, cpu);
    }

    return NULL;
}

void *planificador_corto_plazo(void *arg)
{
    t_scheduler *scheduler = (t_scheduler *)arg;

    while (true)
    {
        sem_wait(&scheduler->sem_ready);
        sem_wait(&scheduler->sem_cpu_libre);

        pthread_mutex_lock(&scheduler->mutex_compactacion);
        bool bloqueado_por_compactacion = scheduler->compactando || scheduler->finalizando_por_bsod; 
        pthread_mutex_unlock(&scheduler->mutex_compactacion);

        if (bloqueado_por_compactacion)
        {
            sem_post(&scheduler->sem_ready);
            sem_post(&scheduler->sem_cpu_libre);
            usleep(50 * 1000);
            continue;
        }

        pthread_mutex_lock(&scheduler->mutex_ready);
        t_pcb *pcb_a_ejecutar = desencolar_ready(scheduler);
        pthread_mutex_unlock(&scheduler->mutex_ready);

        if (pcb_a_ejecutar == NULL)
        {
            // No debería pasar si sem_ready está bien contado, pero por las dudas no se pierde el permiso:
            sem_post(&scheduler->sem_cpu_libre);
            continue;
        }

        t_cpu_conectada *cpu_libre = asignar_pcb_a_cpu_libre(scheduler, pcb_a_ejecutar);

        if (cpu_libre == NULL)
        {
            pthread_mutex_lock(&scheduler->mutex_ready);
            t_queue *cola_destino = (strcmp(scheduler->algoritmo, "CMN") == 0)
                                        ? list_get(scheduler->colas_ready, pcb_a_ejecutar->prioridad)
                                        : scheduler->listo;
            insertar_al_frente_de_cola(cola_destino, pcb_a_ejecutar);
            pthread_mutex_unlock(&scheduler->mutex_ready);

            sem_post(&scheduler->sem_ready);
            continue;
        }

        char *algoritmo_ejecucion = algoritmo_para_pcb(scheduler, pcb_a_ejecutar);

        pthread_mutex_lock(&scheduler->mutex_procesos);

        t_estado estado_anterior = pcb_a_ejecutar->estado;
        pcb_a_ejecutar->estado = EXEC;

        pthread_mutex_unlock(&scheduler->mutex_procesos);

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                pcb_a_ejecutar->pid,
                estado_a_string[estado_anterior],
                estado_a_string[EXEC]);

        t_args_ejecucion_cpu *datos_ejecucion = malloc(sizeof(t_args_ejecucion_cpu));
        datos_ejecucion->scheduler = scheduler;
        datos_ejecucion->cpu = cpu_libre;
        datos_ejecucion->pcb = pcb_a_ejecutar;

        pthread_t hilo_ejecucion;
        pthread_create(&hilo_ejecucion, NULL, worker_ejecucion_cpu, datos_ejecucion);
        pthread_detach(hilo_ejecucion);
    }

    return NULL;
}

bool recibir_contexto_cpu(t_scheduler *scheduler, t_pcb *pcb, t_cpu_conectada *cpu)
{
    int motivo = recibir_operacion(cpu->fd);

    if (motivo == -1)
    {
        log_error(scheduler->logger, "## CPU %d se desconecto", cpu->id);

        pthread_mutex_lock(&scheduler->mutex_compactacion);
        bool desalojo_forzado = scheduler->compactando || scheduler->finalizando_por_bsod; // CAMBIO
        pthread_mutex_unlock(&scheduler->mutex_compactacion);

        t_estado estado_anterior = pcb->estado;
        pcb->estado = READY;
        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);

        pthread_mutex_lock(&scheduler->mutex_ready);
        t_queue *cola_destino = (strcmp(scheduler->algoritmo, "CMN") == 0)
                                    ? list_get(scheduler->colas_ready, pcb->prioridad)
                                    : scheduler->listo;
        insertar_al_frente_de_cola(cola_destino, pcb);
        pthread_mutex_unlock(&scheduler->mutex_ready);

        sem_post(&scheduler->sem_ready);

        if (desalojo_forzado) // CAMBIO
        {
            pthread_mutex_lock(&scheduler->mutex_compactacion);
            scheduler->cpus_pendientes_desalojo--;
            pthread_mutex_unlock(&scheduler->mutex_compactacion);
            sem_post(&scheduler->sem_desalojo_completo);
        }

        return false;
    }

    t_list *valores = recibir_paquete(cpu->fd);
    if (valores == NULL || list_size(valores) < 4)//validacion d paquete de cpu
    {
        int cantidad = valores == NULL ? 0 : list_size(valores);

        log_error(
            scheduler->logger,
            "## CPU %d devolvio un paquete invalido: motivo=%d, elementos=%d",
            cpu->id,
            motivo,
            cantidad
        );

        if (valores != NULL)
            list_destroy_and_destroy_elements(valores, free);

        return false;
    }

    if (motivo == DESALOJO_INIT_PROC && list_size(valores) < 5)
    {
        log_error(
            scheduler->logger,
            "## CPU %d devolvio un paquete INIT_PROC incompleto",
            cpu->id
        );

        list_destroy_and_destroy_elements(valores, free);
        return false;
    }
    pthread_mutex_lock(&scheduler->mutex_cpus);
    cpu->ocupada = false;
    pthread_mutex_unlock(&scheduler->mutex_cpus);

    uint32_t *pid_recibido = list_get(valores, 0);
    uint32_t *direccion_logica = list_get(valores, 1);
    uint32_t *parametro_extra = list_get(valores, 2);
    t_registros *registros_actualizados = list_get(valores, 3);

    char *nombre_mutex = NULL;
    if (motivo == DESALOJO_MUTEX_CREATE || motivo == DESALOJO_MUTEX_LOCK || motivo == DESALOJO_MUTEX_UNLOCK)
    {
        nombre_mutex = (char *)list_get(valores, 2); // acá va el string, no un uint32_t
    }

    if (*pid_recibido != pcb->pid)
    {
        log_warning(scheduler->logger,
                    "CPU devolvio contexto de PID %u, pero Scheduler esperaba PID %u",
                    *pid_recibido,
                    pcb->pid);
    }
    char *archivo_nuevo_proceso = NULL;
    uint32_t prioridad_nuevo_proceso = 0;
    if (motivo == DESALOJO_INIT_PROC)
    {
        archivo_nuevo_proceso = (char *)list_get(valores, 2);
        uint32_t *prioridad_ptr = list_get(valores, 3);
        prioridad_nuevo_proceso = *prioridad_ptr;
        registros_actualizados = list_get(valores, 4); // acá el layout tiene un bloque más que en el resto de las syscalls
    }
    pcb->registros = *registros_actualizados;

    if (motivo == DESALOJO_SLEEP)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: SLEEP", pcb->pid);
        bloquear_por_io(scheduler, pcb, TIPO_IO_SLEEP, 0, *parametro_extra);
    }
    else if (motivo == DESALOJO_STDIN)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: STDIN", pcb->pid);
        bloquear_por_io(scheduler, pcb, TIPO_IO_STDIN, *direccion_logica, *parametro_extra);
    }
    else if (motivo == DESALOJO_STDOUT)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: STDOUT", pcb->pid);
        bloquear_por_io(scheduler, pcb, TIPO_IO_STDOUT, *direccion_logica, *parametro_extra);
    }
    else if (motivo == DESALOJO_MUTEX_CREATE)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: MUTEX_CREATE", pcb->pid);
        ejecutar_mutex_create(scheduler, pcb, nombre_mutex);
        reencolar_ready_y_avisar(scheduler, pcb);
    }
    else if (motivo == DESALOJO_MUTEX_LOCK)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: MUTEX_LOCK", pcb->pid);
        ejecutar_mutex_lock(scheduler, pcb, nombre_mutex);
    }
    else if (motivo == DESALOJO_MUTEX_UNLOCK)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: MUTEX_UNLOCK", pcb->pid);
        ejecutar_mutex_unlock(scheduler, pcb, nombre_mutex);
    }
    else if (motivo == DESALOJO_EXIT)
    {
        log_info( scheduler->logger, "## (%u) - Solicitó syscall: EXIT", pcb->pid );
        t_estado estado_anterior = pcb->estado;
        pcb->estado = EXIT_STATE;

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);
        log_info(scheduler->logger, "## (%u) finalizó su ejecución con motivo de SUCCESS", pcb->pid);

        pedir_finalizacion_proceso(scheduler, pcb->pid);
    }
    else if (motivo == DESALOJO_FIN_QUANTUM)
    {
        pthread_mutex_lock(&scheduler->mutex_compactacion);
        bool es_por_compactacion = scheduler->compactando;
        bool es_por_bsod = scheduler->finalizando_por_bsod; // NUEVO
        pthread_mutex_unlock(&scheduler->mutex_compactacion);

        bool desalojo_forzado = es_por_compactacion || es_por_bsod; // NUEVO

        pthread_mutex_lock(&scheduler->mutex_cpus);                     // NUEVO
        bool es_por_prioridad = cpu->desalojo_por_prioridad_pendiente;  // NUEVO
        uint32_t pid_causante = cpu->pid_causante_desalojo;             // NUEVO
        uint32_t prioridad_causante = cpu->prioridad_causante_desalojo; // NUEVO
        pthread_mutex_unlock(&scheduler->mutex_cpus);                   // NUEVO

        t_estado estado_anterior = pcb->estado;
        pcb->estado = READY;

        if (es_por_bsod) // NUEVO
        {
            log_info(scheduler->logger, "## (%u) - Desalojado por BSOD", pcb->pid);
        }
        else if (es_por_compactacion)
        {
            log_info(scheduler->logger, "## (%u) - Desalojado por compactacion", pcb->pid);
        }
        else if (es_por_prioridad) // NUEVO
        {
            log_info(scheduler->logger,
                     "## (%u) Prioridad: %u - Desalojado por cola más prioritaria por el proceso %u con prioridad %u",
                     pcb->pid, pcb->prioridad, pid_causante, prioridad_causante);
        }
        else
        {
            log_info(scheduler->logger, "## (%u) - Desalojado por fin de quantum", pcb->pid);
        }

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);

        pthread_mutex_lock(&scheduler->mutex_ready);
        if (desalojo_forzado)
        {
            // CAMBIO: ahora respeta el algoritmo (CMN usa colas_ready, no scheduler->listo)
            t_queue *cola_destino = (strcmp(scheduler->algoritmo, "CMN") == 0)
                                        ? list_get(scheduler->colas_ready, pcb->prioridad)
                                        : scheduler->listo;
            insertar_al_frente_de_cola(cola_destino, pcb);
        }
        else
        {
            encolar_ready(scheduler, pcb);
        }
        pthread_mutex_unlock(&scheduler->mutex_ready);

        sem_post(&scheduler->sem_ready);

        if (desalojo_forzado) 
        {
            pthread_mutex_lock(&scheduler->mutex_compactacion);
            scheduler->cpus_pendientes_desalojo--;
            pthread_mutex_unlock(&scheduler->mutex_compactacion);
            sem_post(&scheduler->sem_desalojo_completo);
        }
    }
    // ⚠️ Nota importante: queue_push_front asume cola FIFO/RR simple (scheduler->listo).
    // Si están corriendo con PLANIFICATION_ALGORITHM=CMN (que es lo que tiene el .config actual), tenés que empujar
    // al frente de list_get(scheduler->colas_ready, pcb->prioridad) en vez de scheduler->listo, y la librería commons
    // no trae queue_push_front — vas a necesitar una cola auxiliar (pop todo, push el desalojado, push el resto) o cambiar
    // la estructura a t_list para poder hacer list_add_in_index(cola, 0, pcb). Te lo dejo señalado porque toca la
    // implementación de colas y no quería mezclarlo con el fix del deadlock.
    else if (motivo == DESALOJO_SEG_FAULT)
    {
        t_estado estado_anterior = pcb->estado;
        pcb->estado = EXIT_STATE;

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 pcb->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb->estado]);

        log_info(scheduler->logger, "## (%u) finalizó su ejecución con motivo de SEG_FAULT", pcb->pid);
        pedir_finalizacion_proceso(scheduler, pcb->pid);
    }

    else if (motivo == DESALOJO_MEM_ALLOC)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: MEM_ALLOC", pcb->pid);
        uint32_t id_segmento = *direccion_logica;
        uint32_t tamanio = *parametro_extra;

        bool ok = pedir_creacion_segmento(scheduler, pcb->pid, id_segmento, tamanio);

        if (!ok)
        {
            t_estado estado_anterior = pcb->estado;
            pcb->estado = EXIT_STATE;
            log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                     pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);
            log_info(scheduler->logger, "## (%u) finalizó su ejecución con motivo de OUT_OF_MEMORY", pcb->pid); // revisar OUT OF MEMORY
            pedir_finalizacion_proceso(scheduler, pcb->pid);
        }
        else
        {
            reencolar_ready_y_avisar(scheduler, pcb);
        }
    }
    else if (motivo == DESALOJO_MEM_FREE)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: MEM_FREE", pcb->pid);
        uint32_t id_segmento = *direccion_logica;

        pedir_eliminacion_segmento(scheduler, pcb->pid, id_segmento);
        reencolar_ready_y_avisar(scheduler, pcb);
    }
    else if (motivo == DESALOJO_INIT_PROC)
    {
        log_info(scheduler->logger, "## (%u) - Solicitó syscall: INIT_PROC", pcb->pid);

        crear_proceso_runtime(scheduler, archivo_nuevo_proceso, prioridad_nuevo_proceso);
        // si crear_proceso_runtime devuelve NULL ya se logueó el error adentro; al padre no le afecta

        reencolar_ready_y_avisar(scheduler, pcb); // INIT_PROC no bloquea al que lo pidió
    }
    else
    {
        log_warning(scheduler->logger, "Motivo de desalojo desconocido: %d", motivo);
    }

    list_destroy_and_destroy_elements(valores, free);
    return true;
}

void *controlar_fin_quantum(void *arg)
{
    t_args_quantum *datos = (t_args_quantum *)arg;
    t_scheduler *scheduler = datos->scheduler;
    t_cpu_conectada *cpu = datos->cpu;
    uint64_t mi_token = datos->token_ejecucion;
    int quantum_ms = datos->quantum_ms;

    free(datos);

    usleep(quantum_ms * 1000);

    pthread_mutex_lock(&scheduler->mutex_cpus);

    // Sólo interrumpo si esa CPU sigue ocupada con la MISMA ejecución
    // que arrancó este timer. El chequeo y el send() quedan bajo el
    // MISMO lock: así ningún otro hilo puede cambiar ocupada/token/pcb_actual
    // entre que confirmamos que sigue vigente y que efectivamente mandamos
    // la interrupción.
    bool sigue_vigente = cpu->ocupada && (cpu->token_ejecucion == mi_token);

    if (sigue_vigente)
    {
        int interrupcion = INTERRUPCION;
        send(cpu->fd, &interrupcion, sizeof(int), 0);
    }

    pthread_mutex_unlock(&scheduler->mutex_cpus);

    return NULL;
}

void *controlar_timeout_suspension(void *arg)
{
    t_args_timeout *datos = (t_args_timeout *)arg;
    t_scheduler *scheduler = datos->scheduler;
    uint64_t id_bloqueo = datos->id_bloqueo;

    free(datos);

    usleep(scheduler->suspension_timeout * 1000);

    // --- Paso 1: bajo el lock, solo identificar si corresponde suspender ---
    pthread_mutex_lock(&scheduler->mutex_bloqueos);

    t_bloqueo_activo *bloqueo = NULL;
    for (int i = 0; i < list_size(scheduler->bloqueos_activos); i++)
    {
        t_bloqueo_activo *actual = list_get(scheduler->bloqueos_activos, i);
        if (actual->id == id_bloqueo)
        {
            bloqueo = actual;
            break;
        }
    }

    bool corresponde_suspender = (bloqueo != NULL && bloqueo->pcb->estado == BLOCK);
    t_pcb *pcb_a_suspender = corresponde_suspender ? bloqueo->pcb : NULL;

    pthread_mutex_unlock(&scheduler->mutex_bloqueos); // <-- soltar ANTES de ir a red

    if (!corresponde_suspender)
        return NULL;

    // --- Paso 2: la llamada de red, SIN ningún mutex del scheduler tomado ---
    t_estado estado_anterior = pcb_a_suspender->estado;
    int suspension_result = pedir_suspension_proceso(scheduler, pcb_a_suspender->pid);
    if (suspension_result == 0)
    {
        log_error(scheduler->logger,
                  "## (%u) No se pudo suspender en Kernel Memory (sin espacio en SWAP)",
                  pcb_a_suspender->pid);
    }
    else if (suspension_result == -1)
    {
        log_error(scheduler->logger,
                  "## (%u) No se pudo suspender: se perdio la conexion con Kernel Memory",
                  pcb_a_suspender->pid);
    }

    // --- Paso 3: re-tomar el lock solo para actualizar estado/colas ---
    pthread_mutex_lock(&scheduler->mutex_bloqueos);

    pcb_a_suspender->estado = SUSP_BLOCK;

    pthread_mutex_lock(&scheduler->mutex_susp_block);
    queue_push(scheduler->suspendidos_block, pcb_a_suspender);
    pthread_mutex_unlock(&scheduler->mutex_susp_block);

    log_info(
        scheduler->logger,
        "## (%u) Pasa del estado %s al estado %s por timeout de IO",
        pcb_a_suspender->pid,
        estado_a_string[estado_anterior],
        estado_a_string[pcb_a_suspender->estado]);

    pthread_mutex_unlock(&scheduler->mutex_bloqueos);

    return NULL;
}

void bloquear_por_io(t_scheduler *scheduler, t_pcb *pcb, t_tipo_io tipo_io, uint32_t direccion_logica, uint32_t parametro)
{
    t_estado estado_anterior = pcb->estado;
    pcb->estado = BLOCK;

    log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
             pcb->pid,
             estado_a_string[estado_anterior],
             estado_a_string[pcb->estado]);

    t_cola_io *cola_io = buscar_cola_io(scheduler, tipo_io);

    t_pedido_io *pedido = malloc(sizeof(t_pedido_io));
    pedido->pcb = pcb;
    pedido->tipo = tipo_io;
    pedido->direccion_logica = direccion_logica;
    pedido->parametro = parametro;

    pthread_mutex_lock(&scheduler->mutex_bloqueos);

    uint64_t id_bloqueo = scheduler->siguiente_id_bloqueo++;

    t_bloqueo_activo *bloqueo = malloc(sizeof(t_bloqueo_activo));
    bloqueo->id = id_bloqueo;
    bloqueo->pcb = pcb;

    list_add(scheduler->bloqueos_activos, bloqueo);

    pthread_mutex_unlock(&scheduler->mutex_bloqueos);

    pedido->id_bloqueo = id_bloqueo;

    t_args_timeout *datos_timeout = malloc(sizeof(t_args_timeout));
    datos_timeout->scheduler = scheduler;
    datos_timeout->id_bloqueo = id_bloqueo;

    pthread_t hilo_timeout;

    pthread_create(&hilo_timeout, NULL, controlar_timeout_suspension, datos_timeout);
    pthread_detach(hilo_timeout);
    pthread_mutex_lock(&cola_io->mutex_cola);
    queue_push(cola_io->pedidos, pedido);
    pthread_mutex_unlock(&cola_io->mutex_cola);

    sem_post(&cola_io->sem_pedidos);
}
t_mutex_scheduler *buscar_mutex(t_scheduler *scheduler, char *nombre)
{
    for (int i = 0; i < list_size(scheduler->mutexes); i++)
    {
        t_mutex_scheduler *m = list_get(scheduler->mutexes, i);
        if (strcmp(m->nombre, nombre) == 0)
            return m;
    }
    return NULL;
}
void reencolar_ready_y_avisar(t_scheduler *scheduler, t_pcb *pcb)
{
    t_estado estado_anterior = pcb->estado;
    pcb->estado = READY;
    log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
             pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);

    pthread_mutex_lock(&scheduler->mutex_ready);
    encolar_ready(scheduler, pcb);
    pthread_mutex_unlock(&scheduler->mutex_ready);
    sem_post(&scheduler->sem_ready);
}

// Orden estable por prioridad ascendente (0 = más prioritario). A igual prioridad, mantiene
// el orden de llegada al arreglo (que ya es FIFO = mayor tiempo suspendido primero).
static void ordenar_por_prioridad_estable(t_pcb **arr, int n)
{
    for (int i = 1; i < n; i++)
    {
        t_pcb *actual = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j]->prioridad > actual->prioridad)
        {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = actual;
    }
}

// raaaaro
void intentar_desuspender_procesos(t_scheduler *scheduler)
{
    pthread_mutex_lock(&scheduler->mutex_susp_ready);
    int cantidad = queue_size(scheduler->suspendidos_ready);
    if (cantidad == 0)
    {
        pthread_mutex_unlock(&scheduler->mutex_susp_ready);
        return;
    }

    t_pcb **candidatos = malloc(sizeof(t_pcb *) * cantidad);
    for (int i = 0; i < cantidad; i++)
        candidatos[i] = queue_pop(scheduler->suspendidos_ready);
    pthread_mutex_unlock(&scheduler->mutex_susp_ready);

    ordenar_por_prioridad_estable(candidatos, cantidad);

    for (int i = 0; i < cantidad; i++)
    {
        t_pcb *pcb = candidatos[i];

        if (pedir_desuspension_proceso(scheduler, pcb->pid))
        {
            if (pcb->io_stdin_pendiente)
            {
                pedir_escritura_memoria(scheduler, pcb->pid, pcb->io_stdin_dir_logica,
                                        pcb->io_stdin_datos, pcb->io_stdin_tamanio);
                free(pcb->io_stdin_datos);
                pcb->io_stdin_datos = NULL;
                pcb->io_stdin_pendiente = false;
            }

            t_estado estado_anterior = pcb->estado;
            pcb->estado = READY;

            log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                     pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);

            pthread_mutex_lock(&scheduler->mutex_ready);
            encolar_ready(scheduler, pcb);
            pthread_mutex_unlock(&scheduler->mutex_ready);

            sem_post(&scheduler->sem_ready);
        }
        else
        {
            // no entró (todavía) sin compactar: vuelve a SUSP_READY
            pthread_mutex_lock(&scheduler->mutex_susp_ready);
            queue_push(scheduler->suspendidos_ready, pcb);
            pthread_mutex_unlock(&scheduler->mutex_susp_ready);
        }
    }

    free(candidatos);
}

void ejecutar_mutex_create(t_scheduler *scheduler, t_pcb *pcb, char *nombre)
{
    pthread_mutex_lock(&scheduler->mutex_mutexes);
    if (buscar_mutex(scheduler, nombre) == NULL)
    {
        t_mutex_scheduler *nuevo = malloc(sizeof(t_mutex_scheduler));
        nuevo->nombre = strdup(nombre);
        nuevo->pcb_dueño = NULL;
        nuevo->cola_espera = queue_create();
        list_add(scheduler->mutexes, nuevo);
    }
    pthread_mutex_unlock(&scheduler->mutex_mutexes);
}

void ejecutar_mutex_lock(t_scheduler *scheduler, t_pcb *pcb, char *nombre)
{
    pthread_mutex_lock(&scheduler->mutex_mutexes);
    t_mutex_scheduler *m = buscar_mutex(scheduler, nombre);

    if (m == NULL)
    {
        log_warning(scheduler->logger, "## (%u) MUTEX_LOCK sobre mutex inexistente: %s", pcb->pid, nombre);
        pthread_mutex_unlock(&scheduler->mutex_mutexes);
        reencolar_ready_y_avisar(scheduler, pcb); // helper que hace: estado=READY, log, encolar, sem_post (ver punto 5)
        return;
    }

    if (m->pcb_dueño == NULL)
    {
        m->pcb_dueño = pcb;
        log_info(scheduler->logger, "## (%u) Toma el Mutex %s", pcb->pid, nombre);
        pthread_mutex_unlock(&scheduler->mutex_mutexes);
        reencolar_ready_y_avisar(scheduler, pcb);
        return;
    }

    t_pcb *dueño = NULL;        // NUEVO: variables que sobreviven al unlock de mutex_mutexes
    uint32_t prio_anterior = 0; // NUEVO
    bool hubo_herencia = false; // NUEVO

    // ocupado -> herencia de prioridad (0 = más prioritario, según el esquema de colas CMN)
    if (pcb->prioridad < m->pcb_dueño->prioridad)
    {
        dueño = m->pcb_dueño;             // NUEVO: guardo el puntero
        prio_anterior = dueño->prioridad; // NUEVO: guardo la prioridad vieja
        hubo_herencia = true;             // NUEVO

        if (!dueño->prioridad_heredada)
        {
            dueño->prioridad_original = dueño->prioridad;
            dueño->prioridad_heredada = true;
        }
        dueño->prioridad = pcb->prioridad;
    }

    t_estado estado_anterior = pcb->estado;
    pcb->estado = BLOCK;
    log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
             pcb->pid, estado_a_string[estado_anterior], estado_a_string[pcb->estado]);

    queue_push(m->cola_espera, pcb);
    pthread_mutex_unlock(&scheduler->mutex_mutexes);
    // OJO: acá NO se libera la CPU con sem_post ni se reencola — el proceso queda
    // "colgado" en m->cola_espera hasta que alguien haga MUTEX_UNLOCK.
    if (hubo_herencia)
    {
        log_info(scheduler->logger, "## %u Cambio de prioridad: %u - %u",
                 dueño->pid, prio_anterior, dueño->prioridad);

        reubicar_en_ready_si_corresponde(scheduler, dueño, prio_anterior);
    }
}

void ejecutar_mutex_unlock(t_scheduler *scheduler, t_pcb *pcb, char *nombre)
{
    pthread_mutex_lock(&scheduler->mutex_mutexes);
    t_mutex_scheduler *m = buscar_mutex(scheduler, nombre);

    if (m == NULL || m->pcb_dueño != pcb)
    {
        log_warning(scheduler->logger, "## (%u) intentó liberar un Mutex que no posee: %s", pcb->pid, nombre);
        pthread_mutex_unlock(&scheduler->mutex_mutexes);
        reencolar_ready_y_avisar(scheduler, pcb);
        return;
    }

    log_info(scheduler->logger, "## (%u) Libera el Mutex %s", pcb->pid, nombre);

    if (pcb->prioridad_heredada)
    {
        uint32_t prio_anterior = pcb->prioridad;
        pcb->prioridad = pcb->prioridad_original;
        pcb->prioridad_heredada = false;
        log_info(scheduler->logger, "## %u Cambio de prioridad: %u - %u",
                 pcb->pid, prio_anterior, pcb->prioridad);
    }

    t_pcb *siguiente = queue_is_empty(m->cola_espera) ? NULL : queue_pop(m->cola_espera);
    m->pcb_dueño = siguiente;
    pthread_mutex_unlock(&scheduler->mutex_mutexes);

    if (siguiente != NULL)
    {
        log_info(scheduler->logger, "## (%u) Toma el Mutex %s", siguiente->pid, nombre);
        t_estado estado_anterior = siguiente->estado;
        siguiente->estado = READY;
        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 siguiente->pid, estado_a_string[estado_anterior], estado_a_string[siguiente->estado]);
        pthread_mutex_lock(&scheduler->mutex_ready);
        encolar_ready(scheduler, siguiente);
        pthread_mutex_unlock(&scheduler->mutex_ready);
        sem_post(&scheduler->sem_ready);
    }

    reencolar_ready_y_avisar(scheduler, pcb); // quien liberó también vuelve a READY
}
void inicializar_colas_io(t_scheduler *scheduler)
{
    t_tipo_io tipos[] = {TIPO_IO_STDIN, TIPO_IO_STDOUT, TIPO_IO_SLEEP};

    for (int i = 0; i < 3; i++)
    {
        t_cola_io *cola_io = malloc(sizeof(t_cola_io));

        cola_io->tipo = tipos[i];
        cola_io->socket_io = -1;
        cola_io->io_conectada = false;
        cola_io->pedidos = queue_create();
        cola_io->scheduler = scheduler;

        pthread_mutex_init(&cola_io->mutex_cola, NULL);
        sem_init(&cola_io->sem_pedidos, 0, 0);

        list_add(scheduler->colas_io, cola_io);
    }
}
t_cola_io *buscar_cola_io(t_scheduler *scheduler, t_tipo_io tipo_io)
{
    for (int i = 0; i < list_size(scheduler->colas_io); i++)
    {
        t_cola_io *cola_io = list_get(scheduler->colas_io, i);

        if (cola_io->tipo == tipo_io)
        {
            return cola_io;
        }
    }

    return NULL;
}
void registrar_io(t_scheduler *scheduler, int socket_io, t_tipo_io tipo_io)
{
    t_cola_io *cola_io = buscar_cola_io(scheduler, tipo_io);

    cola_io->socket_io = socket_io;
    cola_io->io_conectada = true;

    pthread_t hilo_io;
    pthread_create(&hilo_io, NULL, worker_cola_io, cola_io);
    pthread_detach(hilo_io);

    log_info(scheduler->logger, "## IO tipo %d conectada", tipo_io);
}

void registrar_cpu(t_scheduler *scheduler, int fd, int32_t id)
{
    t_cpu_conectada *cpu = malloc(sizeof(t_cpu_conectada));
    cpu->fd = fd;
    cpu->id = id;
    cpu->ocupada = false;
    cpu->token_ejecucion = 0;
    cpu->pcb_actual = NULL;                        // NUEVO
    cpu->desalojo_por_prioridad_pendiente = false; // NUEVO
    cpu->pid_causante_desalojo = 0;                // NUEVO
    cpu->prioridad_causante_desalojo = 0;          // NUEVO

    pthread_mutex_lock(&scheduler->mutex_cpus);
    list_add(scheduler->cpus_conectadas, cpu);
    pthread_mutex_unlock(&scheduler->mutex_cpus);

    sem_post(&scheduler->sem_cpu_libre);
}


t_cpu_conectada *asignar_pcb_a_cpu_libre(t_scheduler *scheduler, t_pcb *pcb)
{
    pthread_mutex_lock(&scheduler->mutex_cpus);

    t_cpu_conectada *cpu_libre = NULL;

    for (int i = 0; i < list_size(scheduler->cpus_conectadas); i++)
    {
        t_cpu_conectada *actual = list_get(scheduler->cpus_conectadas, i);

        if (!actual->ocupada)
        {
            cpu_libre = actual;
            break;
        }
    }

    if (cpu_libre != NULL)
    {
        cpu_libre->ocupada = true;
        cpu_libre->pcb_actual = pcb;
        cpu_libre->token_ejecucion++;
    }

    pthread_mutex_unlock(&scheduler->mutex_cpus);

    return cpu_libre;
}
void liberar_cpu(t_scheduler *scheduler, t_cpu_conectada *cpu)
{
    pthread_mutex_lock(&scheduler->mutex_cpus);
    cpu->ocupada = false;
    cpu->pcb_actual = NULL;                        // NUEVO
    cpu->desalojo_por_prioridad_pendiente = false; // NUEVO
    pthread_mutex_unlock(&scheduler->mutex_cpus);

    sem_post(&scheduler->sem_cpu_libre);
}
void desconectar_cpu(t_scheduler *scheduler, t_cpu_conectada *cpu)
{
    pthread_mutex_lock(&scheduler->mutex_cpus);

    for (int i = 0; i < list_size(scheduler->cpus_conectadas); i++)
    {
        if (list_get(scheduler->cpus_conectadas, i) == cpu)
        {
            list_remove(scheduler->cpus_conectadas, i);
            break;
        }
    }

    pthread_mutex_unlock(&scheduler->mutex_cpus);

    close(cpu->fd);
    free(cpu);
}
void *atender_cliente_scheduler(void *arg)
{
    t_args_cliente_scheduler *datos = (t_args_cliente_scheduler *)arg;

    int cliente_fd = datos->cliente_fd;
    t_log *logger = datos->logger;
    t_scheduler *scheduler = datos->scheduler;

    free(datos);

    int8_t respuesta_ok = 0;
    int8_t tipo_modulo;

    int bytes = recv(cliente_fd, &tipo_modulo, sizeof(int8_t), MSG_WAITALL);

    if (bytes <= 0)
    {
        close(cliente_fd);
        return NULL;
    }

    switch (tipo_modulo)
    {
    case CPU:
    {
        int32_t id_cpu_int;
        recv(cliente_fd, &id_cpu_int, sizeof(int32_t), MSG_WAITALL);

        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);

        registrar_cpu(scheduler, cliente_fd, id_cpu_int);

        log_info(logger, "## CPU %d Conectada", id_cpu_int);
        break;
    }
    case IO:
    {
        int8_t tipo_io;
        recv(cliente_fd, &tipo_io, sizeof(int8_t), MSG_WAITALL);

        registrar_io(scheduler, cliente_fd, tipo_io);

        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;
    }

    default:
        log_warning(logger, "Modulo inesperado en Kernel Scheduler: %d", tipo_modulo);
        close(cliente_fd);
        break;
    }

    return NULL;
}

uint8_t *pedir_lectura_memoria(t_scheduler *scheduler, uint32_t pid, uint32_t direccion_logica, uint32_t tamanio)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(LECTURA);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &direccion_logica, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tamanio, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    if (recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) <= 0 || resp != RESP_OK)
    {
        pthread_mutex_unlock(&scheduler->mutex_memoria_io);
        return NULL;
    }

    uint32_t tam_recibido;
    recv(scheduler->socket_memoria_io, &tam_recibido, sizeof(uint32_t), MSG_WAITALL);

    uint8_t *datos = malloc(tam_recibido);
    recv(scheduler->socket_memoria_io, datos, tam_recibido, MSG_WAITALL);

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return datos;
}

bool pedir_escritura_memoria(t_scheduler *scheduler, uint32_t pid, uint32_t direccion_logica, void *datos, uint32_t tamanio)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(ESCRITURA);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &direccion_logica, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tamanio, sizeof(uint32_t));
    agregar_a_paquete(paquete, datos, tamanio);
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}
bool pedir_creacion_segmento(t_scheduler *scheduler, uint32_t pid, uint32_t id_segmento, uint32_t tamanio)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(CREAR_SEGMENTO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &id_segmento, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tamanio, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    if (ok)
    {
        uint32_t base_asignada; // no la usamos, pero hay que drenarla del socket igual
        recv(scheduler->socket_memoria_io, &base_asignada, sizeof(uint32_t), MSG_WAITALL);
    }

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}

bool pedir_eliminacion_segmento(t_scheduler *scheduler, uint32_t pid, uint32_t id_segmento)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(ELIMINAR_SEGMENTO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &id_segmento, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}

// devuelve: 1 = OK, 0 = Kernel Memory respondio RESP_ERR, -1 = fallo de conexion
int pedir_suspension_proceso(t_scheduler *scheduler, uint32_t pid)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(SUSPENDER_PROCESO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    ssize_t recibido = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL);

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);

    if (recibido <= 0)
        return -1; // se cayo la conexion con Kernel Memory

    return (resp == RESP_OK) ? 1 : 0;
}

bool pedir_desuspension_proceso(t_scheduler *scheduler, uint32_t pid)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(DESSUSPENDER_PROCESO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}

bool pedir_finalizacion_proceso(t_scheduler *scheduler, uint32_t pid)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    t_paquete *paquete = crear_paquete(FINALIZAR_PROCESO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    enviar_paquete(paquete, scheduler->socket_memoria_io);
    eliminar_paquete(paquete);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}

bool pedir_creacion_proceso_en_memoria(t_scheduler *scheduler, uint32_t pid, char *path)
{
    pthread_mutex_lock(&scheduler->mutex_memoria_io);

    enviar_creacion_proceso_a_memoria(scheduler->socket_memoria_io, pid, path);

    int8_t resp;
    bool ok = recv(scheduler->socket_memoria_io, &resp, sizeof(int8_t), MSG_WAITALL) > 0 && resp == RESP_OK;

    pthread_mutex_unlock(&scheduler->mutex_memoria_io);
    return ok;
}

t_pcb *crear_proceso_runtime(t_scheduler *scheduler, char *archivo, uint32_t prioridad)
{
    pthread_mutex_lock(&scheduler->mutex_procesos);
    uint32_t pid = scheduler->siguiente_pid++;
    pthread_mutex_unlock(&scheduler->mutex_procesos);

    if (!pedir_creacion_proceso_en_memoria(scheduler, pid, archivo))
    {
        log_error(scheduler->logger, "## (%u) INIT_PROC: Kernel Memory no pudo crear el proceso (%s)", pid, archivo);
        return NULL;
    }

    t_pcb *pcb = malloc(sizeof(t_pcb));
    pcb->pid = pid;
    pcb->prioridad = prioridad;
    pcb->prioridad_heredada = false;
    pcb->estado = NEW;
    memset(&pcb->registros, 0, sizeof(t_registros));
    pcb->tabla_segmentos = list_create();
    pcb->io_stdin_pendiente = false;
    pcb->io_stdin_datos = NULL;

    pthread_mutex_lock(&scheduler->mutex_procesos);
    list_add(scheduler->procesos, pcb);
    pthread_mutex_unlock(&scheduler->mutex_procesos);

    log_info(scheduler->logger, "## (%u) Se crea el proceso - Estado: NEW", pcb->pid);

    pthread_mutex_lock(&scheduler->mutex_new);
    queue_push(scheduler->nuevo, pcb);
    pthread_mutex_unlock(&scheduler->mutex_new);

    sem_post(&scheduler->sem_new); // el planificador de largo plazo lo pasa a READY solo, con la misma lógica que ya usa para los procesos iniciales

    return pcb;
}
void *worker_cola_io(void *arg)
{
    t_cola_io *cola_io = (t_cola_io *)arg;
    t_scheduler *scheduler = cola_io->scheduler;

    while (true)
    {
        sem_wait(&cola_io->sem_pedidos);

        pthread_mutex_lock(&cola_io->mutex_cola);
        t_pedido_io *pedido = queue_pop(cola_io->pedidos);
        pthread_mutex_unlock(&cola_io->mutex_cola);

        while (!cola_io->io_conectada || cola_io->socket_io == -1)
        {
            usleep(100 * 1000);
        }

        void *contenido_a_enviar = NULL;
        uint32_t tam_contenido = 0;
        bool error_memoria = false;

        if (pedido->tipo == TIPO_IO_STDOUT)
        {
            contenido_a_enviar = pedir_lectura_memoria(scheduler, pedido->pcb->pid, pedido->direccion_logica, pedido->parametro);
            if (contenido_a_enviar == NULL)
            {
                log_error(scheduler->logger, "## (%u) Error leyendo memoria para STDOUT", pedido->pcb->pid);
                error_memoria = true;
            }
            else
            {
                tam_contenido = pedido->parametro;
            }
        }

        if (!error_memoria)
        {
            enviar_solicitud_io(cola_io->socket_io, pedido->tipo, pedido->pcb->pid, pedido->parametro,
                                contenido_a_enviar, tam_contenido, scheduler->logger);
        }
        if (contenido_a_enviar)
            free(contenido_a_enviar);

        void *respuesta = NULL;
        if (!error_memoria)
        {
            respuesta = recibir_respuesta_io(cola_io->socket_io);
        }

        if (pedido->tipo == TIPO_IO_STDIN && respuesta != NULL)
        {
            if (pedido->pcb->estado == SUSP_BLOCK)
            {
                // El proceso ya fue suspendido: sus segmentos están en SWAP,
                // no existe memoria principal donde escribir todavía.
                // Guardamos el resultado para volcarlo cuando se des-suspenda
                pedido->pcb->io_stdin_pendiente = true;
                pedido->pcb->io_stdin_dir_logica = pedido->direccion_logica;
                pedido->pcb->io_stdin_tamanio = pedido->parametro;
                pedido->pcb->io_stdin_datos = malloc(pedido->parametro);
                memcpy(pedido->pcb->io_stdin_datos, respuesta, pedido->parametro);

                log_warning(scheduler->logger,
                            "## (%u) IO STDIN completada estando SUSP_BLOCK: escritura diferida hasta la des-suspension",
                            pedido->pcb->pid);
            }
            else
            {
                pedir_escritura_memoria(scheduler, pedido->pcb->pid, pedido->direccion_logica, respuesta, pedido->parametro);
            }
        }
        if (respuesta != NULL)
            free(respuesta);

        t_estado estado_anterior = pedido->pcb->estado;
        pthread_mutex_lock(&scheduler->mutex_bloqueos);

        for (int i = 0; i < list_size(scheduler->bloqueos_activos); i++)
        {
            t_bloqueo_activo *bloqueo =
                list_get(scheduler->bloqueos_activos, i);

            if (bloqueo->id == pedido->id_bloqueo)
            {
                list_remove(scheduler->bloqueos_activos, i);
                free(bloqueo);
                break;
            }
        }
        if (pedido->pcb->estado == BLOCK)
        {
            pedido->pcb->estado = READY;

            pthread_mutex_lock(&scheduler->mutex_ready);
            if (!encolar_ready(scheduler, pedido->pcb))
            {
                pthread_mutex_unlock(&scheduler->mutex_ready);
                pthread_mutex_unlock(&scheduler->mutex_bloqueos);
                free(pedido);
                continue;
            }
            pthread_mutex_unlock(&scheduler->mutex_ready);

            sem_post(&scheduler->sem_ready);
        }
        else if (pedido->pcb->estado == SUSP_BLOCK)
        {
            pthread_mutex_lock(&scheduler->mutex_susp_block);

            int cantidad = queue_size(scheduler->suspendidos_block);

            for (int i = 0; i < cantidad; i++)
            {
                t_pcb *pcb_actual =
                    queue_pop(scheduler->suspendidos_block);

                if (pcb_actual != pedido->pcb)
                {
                    queue_push(scheduler->suspendidos_block, pcb_actual);
                }
            }

            pthread_mutex_unlock(&scheduler->mutex_susp_block);

            pedido->pcb->estado = SUSP_READY;

            pthread_mutex_lock(&scheduler->mutex_susp_ready);
            queue_push(scheduler->suspendidos_ready, pedido->pcb);
            pthread_mutex_unlock(&scheduler->mutex_susp_ready);
        }

        const char *estado_fin_io =
            pedido->pcb->estado == READY
                ? "READY"
                : "SUSP. READY";

        log_info(scheduler->logger, "## (%u) finalizó IO y pasa a %s", pedido->pcb->pid,estado_fin_io );
        log_info(
            scheduler->logger,
            "## (%u) Pasa del estado %s al estado %s",
            pedido->pcb->pid,
            estado_a_string[estado_anterior],
            estado_a_string[pedido->pcb->estado]);

        pthread_mutex_unlock(&scheduler->mutex_bloqueos);

        free(pedido);
    }

    return NULL;
}

// Busca, entre las CPUs ocupadas, la que está ejecutando el proceso de PEOR prioridad
// (número más alto). Si esa prioridad es peor que la del pcb que acaba de entrar a READY
// y el desalojo entre colas está habilitado, le manda una interrupción.
void intentar_desalojo_por_prioridad(t_scheduler *scheduler, t_pcb *pcb_entrante)
{
    if (!scheduler->desalojo_entre_colas) // nunca le doy valor a este desalojo
        return;
    if (strcmp(scheduler->algoritmo, "CMN") != 0)
        return; // la prioridad solo tiene sentido en Colas Multinivel

    pthread_mutex_lock(&scheduler->mutex_cpus);

    t_cpu_conectada *cpu_a_desalojar = NULL;

    for (int i = 0; i < list_size(scheduler->cpus_conectadas); i++)
    {
        t_cpu_conectada *cpu = list_get(scheduler->cpus_conectadas, i);

        if (!cpu->ocupada || cpu->pcb_actual == NULL)
            continue;
        if (cpu->desalojo_por_prioridad_pendiente)
            continue; // ya le mandamos una interrupción, no lo bombardeemos
        if (cpu->pcb_actual->prioridad <= pcb_entrante->prioridad)
            continue; // está corriendo algo igual o más prioritario, no corresponde

        if (cpu_a_desalojar == NULL ||
            cpu->pcb_actual->prioridad > cpu_a_desalojar->pcb_actual->prioridad)
        {
            cpu_a_desalojar = cpu;
        }
    }

    if (cpu_a_desalojar != NULL)
    {
        cpu_a_desalojar->desalojo_por_prioridad_pendiente = true;
        cpu_a_desalojar->pid_causante_desalojo = pcb_entrante->pid;
        cpu_a_desalojar->prioridad_causante_desalojo = pcb_entrante->prioridad;

        int interrupcion = INTERRUPCION;
        send(cpu_a_desalojar->fd, &interrupcion, sizeof(int), 0);
    }

    pthread_mutex_unlock(&scheduler->mutex_cpus);
}

// Reemplazo casero de queue_push_front (no existe en so-commons-library):
// saca todo de la cola, mete primero el pcb desalojado y después el resto en su orden original.
void insertar_al_frente_de_cola(t_queue *cola, t_pcb *pcb)
{
    t_queue *temp = queue_create();
    queue_push(temp, pcb);

    while (!queue_is_empty(cola))
        queue_push(temp, queue_pop(cola));

    while (!queue_is_empty(temp))
        queue_push(cola, queue_pop(temp));

    queue_destroy(temp);
}

// utils_scheduler.c
bool quitar_de_colas_ready(t_scheduler *scheduler, t_pcb *pcb, uint32_t prioridad_actual)
{
    if (strcmp(scheduler->algoritmo, "CMN") != 0)
        return false;
    if (prioridad_actual >= (uint32_t)scheduler->cantidad_colas)
        return false;

    t_queue *cola = list_get(scheduler->colas_ready, prioridad_actual);
    t_queue *temp = queue_create();
    bool encontrado = false;

    while (!queue_is_empty(cola))
    {
        t_pcb *actual = queue_pop(cola);
        if (actual == pcb && !encontrado)
        {
            encontrado = true;
            continue;
        }
        queue_push(temp, actual);
    }
    while (!queue_is_empty(temp))
        queue_push(cola, queue_pop(temp));
    queue_destroy(temp);
    return encontrado;
}

// Saca al pcb de su cola de READY vieja y lo reinserta en la que corresponde
// a su prioridad actual. Se usa después de heredar/revertir prioridad.
void reubicar_en_ready_si_corresponde(t_scheduler *scheduler, t_pcb *pcb, uint32_t prioridad_vieja)
{
    if (strcmp(scheduler->algoritmo, "CMN") != 0)
        return;

    pthread_mutex_lock(&scheduler->mutex_ready);
    if (pcb->estado == READY && quitar_de_colas_ready(scheduler, pcb, prioridad_vieja))
        encolar_ready(scheduler, pcb); // usa pcb->prioridad, ya actualizada
    pthread_mutex_unlock(&scheduler->mutex_ready);
}

bool encolar_ready(t_scheduler *scheduler, t_pcb *pcb)
{
    if (strcmp(scheduler->algoritmo, "CMN") == 0)
    {
        if (pcb->prioridad >= (uint32_t)scheduler->cantidad_colas)
        {
            log_warning(scheduler->logger,
                        "## (%u) Prioridad fuera de rango: %u",
                        pcb->pid,
                        pcb->prioridad);
            return false;
        }

        t_queue *cola = list_get(scheduler->colas_ready, pcb->prioridad);
        queue_push(cola, pcb);
        intentar_desalojo_por_prioridad(scheduler, pcb); // NUEVO
        return true;
    }

    queue_push(scheduler->listo, pcb);
    return true;
}

t_pcb *desencolar_ready(t_scheduler *scheduler)
{
    if (strcmp(scheduler->algoritmo, "CMN") == 0)
    {
        for (int i = 0; i < scheduler->cantidad_colas; i++)
        {
            t_queue *cola = list_get(scheduler->colas_ready, i);

            if (!queue_is_empty(cola))
            {
                return queue_pop(cola);
            }
        }

        return NULL;
    }

    return queue_pop(scheduler->listo);
}

char *algoritmo_para_pcb(t_scheduler *scheduler, t_pcb *pcb)
{
    if (strcmp(scheduler->algoritmo, "CMN") == 0)
    {
        return scheduler->algoritmos_colas[pcb->prioridad];
    }

    return scheduler->algoritmo;
}
