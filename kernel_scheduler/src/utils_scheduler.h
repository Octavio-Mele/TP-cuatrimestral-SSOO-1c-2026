#ifndef utils_shceduler_h_
#define utils_shceduler_h_

#include <utils/utils.h>

typedef struct {
    t_queue* nuevo;
    t_queue* listo;
    t_queue* bloqueados_sleep;

    pthread_mutex_t mutex_new; //para proteger a new cada vez q hagan queue-pop o push
    pthread_mutex_t mutex_ready;//idem a ready 
    pthread_mutex_t mutex_block;

    sem_t sem_new;
    sem_t sem_ready;
    sem_t sem_cpu_libre;
    sem_t sem_block;

    int socket_cpu;

    t_log* logger;
    char* algoritmo; //FIFO o RR (guardado en el config)
    int quantum; //tmb lo saca del config
} t_scheduler;

void* planificador_largo_plazo(void*);
void* planificador_corto_plazo(void*);
void enviar_proceso_a_cpu(int socket_cpu, t_pcb* pcb);
void recibir_contexto_cpu(t_scheduler* scheduler, t_pcb* pcb);
void bloquear_por_sleep(t_scheduler* scheduler, t_pcb* pcb, uint32_t tiempo_sleep);
#endif
