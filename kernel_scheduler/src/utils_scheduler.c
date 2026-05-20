#include <utils_scheduler.h>


void* planificador_largo_plazo(void* arg)
{
    t_scheduler* scheduler = (t_scheduler*) arg;

    while (true) {
        sem_wait(&scheduler->sem_new); //espera a q haya al menos uno en new

        pthread_mutex_lock(&scheduler->mutex_new); //bloquea el acceso a NEW
        t_pcb* pcb_a_planificar = queue_pop(scheduler->nuevo);
        pthread_mutex_unlock(&scheduler->mutex_new);

        t_estado estado_anterior = pcb_a_planificar->estado;
        pcb_a_planificar->estado = READY;

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
        
                 pcb_a_planificar->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb_a_planificar->estado]);

        pthread_mutex_lock(&scheduler->mutex_ready);
        queue_push(scheduler->listo, pcb_a_planificar);
        pthread_mutex_unlock(&scheduler->mutex_ready);

        sem_post(&scheduler->sem_ready);//avisa q hay un proceso disponible en READY
    }

    return NULL;
}
void enviar_proceso_a_cpu(int socket_cpu, t_pcb* pcb)
{
    t_paquete* paquete = crear_paquete(DESPACHAR_PROCESO);

    agregar_a_paquete(paquete, &pcb->pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &pcb->registros, sizeof(t_registros));

    enviar_paquete(paquete, socket_cpu);
    eliminar_paquete(paquete);
}

void* planificador_corto_plazo(void* arg) 
//Por ahora, como CPU real todavía no ejecuta, sem_cpu_libre se libera dentro del mismo planificador. Más adelante, cuando CPU responda, 
//ese sem_post(&sem_cpu_libre) debería hacerse cuando vuelva la respuesta de CPU.
{
    t_scheduler* scheduler = (t_scheduler*) arg;

    while (true) {
        sem_wait(&scheduler->sem_ready);
        sem_wait(&scheduler->sem_cpu_libre);

        pthread_mutex_lock(&scheduler->mutex_ready);
        t_pcb* pcb_a_ejecutar = queue_pop(scheduler->listo);
        pthread_mutex_unlock(&scheduler->mutex_ready);

        t_estado estado_anterior = pcb_a_ejecutar->estado;
        pcb_a_ejecutar->estado = EXEC;

        log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s",
                 pcb_a_ejecutar->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb_a_ejecutar->estado]);

        if (strcmp(scheduler->algoritmo, "FIFO") == 0) {
            log_info(scheduler->logger, "## (%u) Ejecutando por FIFO", pcb_a_ejecutar->pid);

                        enviar_proceso_a_cpu(scheduler->socket_cpu, pcb_a_ejecutar);
        }
        else if (strcmp(scheduler->algoritmo, "RR") == 0) {
            log_info(scheduler->logger, "## (%u) Ejecutando por RR con quantum %d ms",
                     pcb_a_ejecutar->pid,
                     scheduler->quantum);

            usleep(scheduler->quantum * 1000);

            estado_anterior = pcb_a_ejecutar->estado;
            pcb_a_ejecutar->estado = READY;

            log_info(scheduler->logger, "## (%u) Pasa del estado %s al estado %s por fin de quantum",
                     pcb_a_ejecutar->pid,
                     estado_a_string[estado_anterior],
                     estado_a_string[pcb_a_ejecutar->estado]);

            pthread_mutex_lock(&scheduler->mutex_ready);
            queue_push(scheduler->listo, pcb_a_ejecutar);
            pthread_mutex_unlock(&scheduler->mutex_ready);

            sem_post(&scheduler->sem_cpu_libre);
            sem_post(&scheduler->sem_ready);
        }
        else {
            log_warning(scheduler->logger, "Algoritmo de corto plazo desconocido: %s",
                        scheduler->algoritmo);

            sem_post(&scheduler->sem_cpu_libre);
        }
    }

    return NULL;
}