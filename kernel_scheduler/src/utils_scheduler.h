#ifndef utils_shceduler_h_
#define utils_shceduler_h_

#include <utils/utils.h>

typedef struct  {
    t_queue* nuevo;
    t_queue* listo;
    t_list* colas_io;
    t_list* procesos;
    int socket_memoria;

    pthread_mutex_t mutex_new;
    pthread_mutex_t mutex_ready;
    pthread_mutex_t mutex_io;
    pthread_mutex_t mutex_procesos;

    sem_t sem_new;
    sem_t sem_ready;
    sem_t sem_cpu_libre;

    int socket_cpu;

    t_log* logger;
    char* algoritmo;
    int quantum;
} t_scheduler;
typedef struct {
    t_pcb* pcb;
    t_tipo_io tipo;
    uint32_t parametro;
} t_pedido_io;

typedef struct {
    t_tipo_io tipo;
    int socket_io;
    bool io_conectada;
    t_queue* pedidos;
    pthread_mutex_t mutex_cola;
    sem_t sem_pedidos;
    t_scheduler* scheduler;
} t_cola_io;

typedef struct {
    int cliente_fd;
    t_log* logger;
    t_scheduler* scheduler;
} t_args_cliente_scheduler;

void* atender_cliente_scheduler(void* arg);
void* planificador_largo_plazo(void*);
void* planificador_corto_plazo(void*);
void enviar_proceso_a_cpu(int socket_cpu, t_pcb* pcb);
void recibir_contexto_cpu(t_scheduler* scheduler, t_pcb* pcb);
void bloquear_por_io(t_scheduler* scheduler, t_pcb* pcb, t_tipo_io tipo_io, uint32_t parametro);
void inicializar_colas_io(t_scheduler* scheduler);
t_cola_io* buscar_cola_io(t_scheduler* scheduler, t_tipo_io tipo_io);
void registrar_io(t_scheduler* scheduler, int socket_io, t_tipo_io tipo_io);
void* worker_cola_io(void* arg);
void* monitor_bsod_largo_plazo(void* arg);
void finalizar_todos_por_bsod(t_scheduler* scheduler);
#endif
