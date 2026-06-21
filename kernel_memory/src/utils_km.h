#ifndef KERNEL_MEMORY_H_
#define KERNEL_MEMORY_H_
#include <stdint.h>
#include <stdbool.h>
#include <commons/log.h>
#include <commons/collections/list.h>

typedef enum { //ver y lo sacamos 
    OP_KM_CREATE_PROCESS  = 20,
    OP_KM_GET_INSTRUCTION = 21,
    OP_KM_GET_FREE_SPACE  = 22,
    OP_KM_READ_MEM        = 23,
    OP_KM_WRITE_MEM       = 24,
    OP_KM_END_PROCESS     = 25,
} t_op_km;

typedef struct{
    uint32_t pid;
    char** instrucciones;
    uint32_t cant_instrucciones;
    t_list* tabla_segmentos;
} t_proceso_km;

typedef struct {
    uint32_t id_segmento;
    uint32_t base;
    uint32_t limite;
} t_segmento;

typedef struct {
    uint32_t base;
    uint32_t tamanio;
} t_hueco;

typedef struct {
    int socket;
    uint32_t id;
    uint32_t tamanio;
    uint32_t base_global;
} t_memory_stick;

t_proceso_km *search_process(uint32_t pid);
bool process_exists(uint32_t pid);
void free_process(t_proceso_km *p);
int contar_instrucciones(char **instrucciones);
void op_create_process(t_list* valores, int fd, t_log *logger);
void op_get_instruction(t_list* valores, int fd, t_log *logger);
void op_get_free_space(int fd);
void op_read_mem(int fd, t_log *logger);
void op_write_mem(int fd, t_log *logger);
void op_end_process(int fd, t_log *logger);
void *loop_operaciones(void *arg);
void despachar_cliente(int cliente_fd, t_log *logger);

char **load_instructions(char *path);
void   liberar_instrucciones(char **instrucciones);

char *buscar_instruccion(uint32_t pid, uint32_t pc);


#endif