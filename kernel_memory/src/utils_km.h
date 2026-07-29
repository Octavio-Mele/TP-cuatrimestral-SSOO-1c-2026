#ifndef KERNEL_MEMORY_H_
#define KERNEL_MEMORY_H_
#include <stdint.h>
#include <stdbool.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <utils/utils.h>

typedef enum { //ver y lo sacamos 
    OP_KM_CREATE_PROCESS  = 20,
    OP_KM_GET_INSTRUCTION = 21,
    OP_KM_GET_FREE_SPACE  = 22,
    OP_KM_READ_MEM        = 23,
    OP_KM_WRITE_MEM       = 24,
    OP_KM_END_PROCESS     = 25,
    OP_KM_CREATE_SEGMENT,
    OP_KM_DELETE_SEGMENT,
    OP_KM_GET_CONTEXT,
    OP_KM_UPDATE_CONTEXT
} t_op_km;

typedef struct{
    uint32_t pid;
    char** instrucciones;
    uint32_t cant_instrucciones;
    t_list* tabla_segmentos;
    t_list* tabla_segmentos_swap;
    t_registros registros;         // contexto de ejecución (PC, AX, BX, ...)

} t_proceso_km;

typedef struct {
    uint32_t id_segmento;
    uint32_t base;
    uint32_t limite;
} t_segmento;

typedef struct {
    uint32_t id_segmento;
    uint32_t tamanio;   // tamaño real (no redondeado a bloque)
    t_list*  bloques;   // lista de uint32_t* con los números de bloque usados, en orden
} t_segmento_swap;

typedef struct {
    uint32_t base;
    uint32_t tamanio;
} t_hueco;

typedef struct {
    int socket;
    uint32_t id;
    uint32_t tamanio;
    uint32_t base_global;
    int32_t  puerto_cpu; 
    char     ip[16];   
    pthread_mutex_t mutex_transaccion;  
} t_memory_stick;


typedef enum {
    ALLOC_BEST_FIT,
    ALLOC_WORST_FIT,
} t_alloc_strategy;


t_proceso_km *search_process(uint32_t pid);
bool process_exists(uint32_t pid);
void free_process(t_proceso_km *p);
int contar_instrucciones(char **instrucciones);


void op_create_process(t_list* valores, int fd, t_log *logger);
void op_get_instruction(t_list* valores, int fd, t_log *logger);
void op_get_free_space(int fd);
void op_create_segment(t_list *valores, int fd, t_log *logger);
void op_delete_segment(t_list *valores, int fd, t_log *logger);
void op_read_mem(t_list *valores, int fd, t_log *logger);
void op_write_mem(t_list *valores, int fd, t_log *logger);
void op_end_process(t_list *valores, int fd, t_log *logger);
void op_save_context(t_list *valores, int fd, t_log *logger);
void op_load_context(t_list *valores, int fd, t_log *logger);
void op_suspend_process(t_list *valores, int fd, t_log *logger);   // NUEVO: SUSPENDER_PROCESO
void op_unsuspend_process(t_list *valores, int fd, t_log *logger); // NUEVO: DESSUSPENDER_PROCESO
void op_consultar_sticks(int fd);
void notificar_memoria_disponible(t_log *logger);                 // NUEVO: aviso al KS


void *loop_operaciones(void *arg);
void despachar_cliente(int cliente_fd, t_log *logger);
char **load_instructions(char *path);
void   liberar_instrucciones(char **instrucciones);

t_hueco *buscar_hueco(uint32_t tamanio);
void liberar_segmento_en_huecos(uint32_t base, uint32_t tamanio);
void fusionar_huecos(void);

uint32_t traducir_direccion(t_proceso_km *proc, uint32_t dir_logica, uint32_t tamanio_acceso);

t_memory_stick *stick_para_dir(uint32_t dir_fisica_global);
uint32_t dir_en_stick(t_memory_stick *ms, uint32_t dir_fisica_global);
 
uint8_t *leer_de_sticks(uint32_t dir_fisica_global, uint32_t tamanio, t_log *logger);
int escribir_en_sticks(uint32_t dir_fisica_global, uint8_t *data, uint32_t tamanio, t_log *logger);

// Prototipos (las definiciones pueden ir más abajo en el archivo)
int obtener_ks_fd(void);
void asignar_conexion_ks(int cliente_fd);

//char *buscar_instruccion(uint32_t pid, uint32_t pc);


#endif