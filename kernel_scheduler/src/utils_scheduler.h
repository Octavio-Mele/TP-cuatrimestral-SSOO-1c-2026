#ifndef utils_shceduler_h_
#define utils_shceduler_h_

#include <utils/utils.h>

typedef struct
{
    t_queue *nuevo;
    t_queue *listo;
    t_list *colas_ready;
    char **algoritmos_colas;
    int cantidad_colas;
    bool desalojo_entre_colas;
    t_list *colas_io;
    t_queue *suspendidos_block;
    t_queue *suspendidos_ready;
    t_list *bloqueos_activos;
    t_list *procesos;
    t_list *cpus_conectadas;
    t_list *mutexes;

    int socket_memoria;
    int socket_memoria_io;

    pthread_mutex_t mutex_memoria_io;
    pthread_mutex_t mutex_new;
    pthread_mutex_t mutex_ready;
    pthread_mutex_t mutex_io;
    pthread_mutex_t mutex_procesos;
    pthread_mutex_t mutex_susp_block;
    pthread_mutex_t mutex_susp_ready;
    pthread_mutex_t mutex_bloqueos;
    pthread_mutex_t mutex_compactacion;
    pthread_mutex_t mutex_cpus;
    pthread_mutex_t mutex_mutexes;
    
    sem_t sem_new;
    sem_t sem_ready;
    sem_t sem_cpu_libre;
    sem_t sem_desalojo_completo;


    t_log *logger;
    char *algoritmo;
    int quantum;
    int suspension_timeout;
    uint64_t siguiente_id_bloqueo;
    uint32_t siguiente_pid;
    bool compactando;
    int cpus_pendientes_desalojo;
    bool finalizando_por_bsod; 
} t_scheduler;
typedef struct
{
    int fd;
    int32_t id;
    bool ocupada;
    uint64_t token_ejecucion;
    t_pcb *pcb_actual;                    // NUEVO: qué proceso está ejecutando esta CPU (NULL si ninguno)
    bool desalojo_por_prioridad_pendiente; // NUEVO: ya se le mandó una interrupción por este motivo
    uint32_t pid_causante_desalojo;        // NUEVO: quién lo desalojó (para el log)
    uint32_t prioridad_causante_desalojo;  // NUEVO
} t_cpu_conectada;
typedef struct
{
    t_scheduler *scheduler;
    t_cpu_conectada *cpu;
    t_pcb *pcb;
} t_args_ejecucion_cpu;
typedef struct
{
    char *nombre;
    t_pcb *pcb_dueño;      // NULL si está libre
    t_queue *cola_espera;  // PCBs bloqueados esperando el mutex
} t_mutex_scheduler;
typedef struct
{
    uint64_t id;
    t_pcb *pcb;
} t_bloqueo_activo;

typedef struct
{
    t_scheduler* scheduler;
    t_cpu_conectada* cpu;
    uint64_t token_ejecucion;
    int quantum_ms;
} t_args_quantum;

typedef struct {
    t_scheduler* scheduler;
    uint64_t id_bloqueo;
} t_args_timeout;
typedef struct
{
    t_pcb *pcb;
    t_tipo_io tipo;
    uint32_t direccion_logica;
    uint32_t parametro; // tamaño (STDIN/STDOUT) o tiempo (SLEEP)
    uint64_t id_bloqueo;
} t_pedido_io;

typedef struct
{
    t_tipo_io tipo;
    int socket_io;
    bool io_conectada;
    t_queue *pedidos;
    pthread_mutex_t mutex_cola;
    sem_t sem_pedidos;
    t_scheduler *scheduler;
} t_cola_io;

typedef struct
{
    int cliente_fd;
    t_log *logger;
    t_scheduler *scheduler;
} t_args_cliente_scheduler;

void *atender_cliente_scheduler(void *arg);
void *planificador_largo_plazo(void *);
void *planificador_corto_plazo(void *);
void enviar_proceso_a_cpu(int socket_cpu, t_pcb *pcb);
bool recibir_contexto_cpu(t_scheduler *scheduler, t_pcb *pcb, t_cpu_conectada *cpu);
void desconectar_cpu(t_scheduler *scheduler, t_cpu_conectada *cpu);
void bloquear_por_io(t_scheduler *scheduler, t_pcb *pcb, t_tipo_io tipo_io, uint32_t direccion_logica, uint32_t parametro);
void reencolar_ready_y_avisar(t_scheduler *scheduler, t_pcb *pcb);
void inicializar_colas_io(t_scheduler *scheduler);
t_cola_io *buscar_cola_io(t_scheduler *scheduler, t_tipo_io tipo_io);
void registrar_io(t_scheduler *scheduler, int socket_io, t_tipo_io tipo_io);
void *worker_cola_io(void *arg);
void *monitor_bsod_largo_plazo(void *arg);
void finalizar_todos_por_bsod(t_scheduler *scheduler);
void* controlar_timeout_suspension(void* arg);
int pedir_suspension_proceso(t_scheduler *scheduler, uint32_t pid);   
bool pedir_desuspension_proceso(t_scheduler *scheduler, uint32_t pid);   
void intentar_desuspender_procesos(t_scheduler *scheduler);              
bool encolar_ready(t_scheduler *scheduler, t_pcb *pcb);
t_pcb *desencolar_ready(t_scheduler *scheduler);
char *algoritmo_para_pcb(t_scheduler *scheduler, t_pcb *pcb);
void registrar_cpu(t_scheduler *scheduler, int fd, int32_t id);
t_cpu_conectada *asignar_pcb_a_cpu_libre(t_scheduler *scheduler, t_pcb *pcb);
void liberar_cpu(t_scheduler *scheduler, t_cpu_conectada *cpu);
void* controlar_fin_quantum(void* arg);
void *monitor_compactacion(void *arg); // reemplaza/absorbe la lógica que estaba en monitor_bsod
void desalojar_cpus_por_compactacion(t_scheduler *scheduler);
void desalojar_cpus_por_bsod(t_scheduler *scheduler); 
uint8_t *pedir_lectura_memoria(t_scheduler *scheduler, uint32_t pid, uint32_t direccion_logica, uint32_t tamanio);
bool pedir_creacion_segmento(t_scheduler *scheduler, uint32_t pid, uint32_t id_segmento, uint32_t tamanio);
bool pedir_eliminacion_segmento(t_scheduler *scheduler, uint32_t pid, uint32_t id_segmento);
bool pedir_escritura_memoria(t_scheduler *scheduler, uint32_t pid, uint32_t direccion_logica, void *datos, uint32_t tamanio);
bool pedir_finalizacion_proceso(t_scheduler *scheduler, uint32_t pid);
bool pedir_creacion_proceso_en_memoria(t_scheduler *scheduler, uint32_t pid, char *path);
t_pcb *crear_proceso_runtime(t_scheduler *scheduler, char *archivo, uint32_t prioridad);
void intentar_desalojo_por_prioridad(t_scheduler *scheduler, t_pcb *pcb_entrante);
void insertar_al_frente_de_cola(t_queue *cola, t_pcb *pcb);
bool quitar_de_colas_ready(t_scheduler *scheduler, t_pcb *pcb, uint32_t prioridad_actual);
void reubicar_en_ready_si_corresponde(t_scheduler *scheduler, t_pcb *pcb, uint32_t prioridad_vieja);
void *worker_ejecucion_cpu(void *arg);
#endif