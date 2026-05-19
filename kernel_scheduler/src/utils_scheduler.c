#include <utils_scheduler.h>

void planificador_largo_plazo(t_queue* nuevo, t_queue* listo, t_log* logger) {
    if (!queue_is_empty(nuevo)) {
        // 1. Sacamos el PUNTERO al PCB de la cola NEW
        t_pcb* pcb_a_planificar = queue_pop(nuevo);

        // 2. Actualizamos el estado (NEW -> READY) y Guardamos el anterior
        t_estado estado_anterior = pcb_a_planificar->estado; 
        pcb_a_planificar->estado = READY; 

        // 3. Lo metemos en la cola de READY
        queue_push(listo, pcb_a_planificar);

        // 4. Mostramos los datos leídos usando el puntero
        printf("Datos leidos - PID: %u\n", pcb_a_planificar->pid);

        // 5. LOG OBLIGATORIO
        log_info(logger, "## (%u) Pasa del estado %s al estado %s", 
                 pcb_a_planificar->pid, 
                 estado_a_string[estado_anterior], 
                 estado_a_string[pcb_a_planificar->estado]);
    }
}
void planificador_corto_plazo(t_queue* listo, t_log* logger, char* algoritmo, int quantum)
{
    if (queue_is_empty(listo)) {
        log_info(logger, "No hay procesos en READY para planificar");
        return;
    }

    t_pcb* pcb_a_ejecutar = queue_pop(listo);

    t_estado estado_anterior = pcb_a_ejecutar->estado;
    pcb_a_ejecutar->estado = EXEC;

    log_info(logger, "## (%u) Pasa del estado %s al estado %s",
             pcb_a_ejecutar->pid,
             estado_a_string[estado_anterior],
             estado_a_string[pcb_a_ejecutar->estado]);

    if (strcmp(algoritmo, "FIFO") == 0) {
        log_info(logger, "## (%u) Ejecutando por FIFO", pcb_a_ejecutar->pid);
    }
    else if (strcmp(algoritmo, "RR") == 0) {
        log_info(logger, "## (%u) Ejecutando por RR con quantum %d ms",
                 pcb_a_ejecutar->pid,
                 quantum);

        usleep(quantum * 1000);

        estado_anterior = pcb_a_ejecutar->estado;
        pcb_a_ejecutar->estado = READY;

        queue_push(listo, pcb_a_ejecutar);

        log_info(logger, "## (%u) Pasa del estado %s al estado %s por fin de quantum",
                 pcb_a_ejecutar->pid,
                 estado_a_string[estado_anterior],
                 estado_a_string[pcb_a_ejecutar->estado]);
    }
    else {
        log_warning(logger, "Algoritmo de corto plazo desconocido: %s", algoritmo);
    }
}