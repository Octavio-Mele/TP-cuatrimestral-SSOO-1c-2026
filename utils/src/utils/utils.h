#ifndef UTILS_HELLO_H_
#define UTILS_HELLO_H_

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/collections/queue.h>
#include <sys/socket.h>  
#include <netdb.h>
#include <pthread.h>
#include <unistd.h>
#include <semaphore.h>
#include <stdbool.h>

// identificación de operaciones
typedef enum {
    FETCH,
    EXECUTE,
    LECTURA,
    ESCRITURA,
    INTERRUPCION,
    DESALOJO_FIN_QUANTUM,
    DESALOJO_SLEEP,
    DESALOJO_EXIT,
    DESALOJO_STDIN,
    DESALOJO_STDOUT,
    DESALOJO_SEG_FAULT,
    DESALOJO_MUTEX_CREATE,
    DESALOJO_MUTEX_LOCK,
    DESALOJO_MUTEX_UNLOCK,
    DESALOJO_MEM_ALLOC,
    DESALOJO_MEM_FREE,
    DESALOJO_INIT_PROC,
    // Códigos genéricos
    MENSAJE,
    PAQUETE,
    CREAR_PROCESO,
    MEMORIA_CORRUPTA, // op code para el BSOD (mem corrupta)
    DESPACHAR_PROCESO,
    FINALIZAR_PROCESO,     
    CREAR_SEGMENTO,        // pedir memoria para un segmento
    ELIMINAR_SEGMENTO,     
    GET_FREE_SPACE,        
    GUARDAR_CONTEXTO,      
    CARGAR_CONTEXTO,       
    COMPACTAR,             
    COMPACTAR_OK,  
    DESALOJO_CPUS_OK,        
    SUSPENDER_PROCESO,     // ks a km: mover segmentos a swap: para check final
    DESSUSPENDER_PROCESO,  // ks a km: restaurar segmentos desde swap: para check final
    CONSULTAR_MEMORY_STICKS, // NUEVO: cpu a km, pide la lista de sticks conectados
} op_code;

//Instrucciones
typedef enum {
    NOOP,
    SET,
    SUM,
    SUB,
    JNZ,
    SLEEP,
    STDIN,
    STDOUT,
    EXIT,
    MOV_IN,
    MOV_OUT,
    COPY_MEM,
    MUTEX_CREATE,
    MUTEX_LOCK,
    MUTEX_UNLOCK,
    MEM_ALLOC,
    MEM_FREE,
    INIT_PROC,
    UNKNOWN
} t_instrucciones;

// registros
typedef struct {
    uint32_t PC;      // Program Counter
    uint8_t AX, BX, CX, DX; // Registros de 1 byte
    uint32_t EAX, EBX, ECX, EDX, SI, DI; // Registros extendidos - 4 bytes
} t_registros;
typedef enum
{
    CPU              = 1,
    KERNEL_SCHEDULER = 2,
    MEMORY_STICK     = 3,
    SWAP             = 4,
    IO               = 5
} t_modulo;

// NUEVO: info de un Memory Stick, usada para que la CPU sepa a dónde conectarse
typedef struct {
    uint32_t id;
    uint32_t base_global;
    uint32_t tamanio;
    int32_t  puerto_cpu;
    char     ip[16];
} t_stick_info;

typedef enum
{
    TIPO_IO_STDIN = 1, //entrada por teclado
    TIPO_IO_STDOUT = 2, //salida por pantalla/log
    TIPO_IO_SLEEP = 3 //espera por tiempo
} t_tipo_io;

extern const char* estado_a_string[];
typedef enum {
    NEW,
    READY,
    EXEC,
    BLOCK,
    SUSP_READY,
    SUSP_BLOCK,
    EXIT_STATE // Usamos EXIT_STATE para no confundir con la syscall EXIT
    } t_estado;

typedef struct {
    uint32_t pid;           // ID del proceso [cite: 176]
    uint32_t prioridad; 
    uint32_t prioridad_original;   
    bool prioridad_heredada;     
    t_estado estado;        // Estado actual dentro de los 7 estados 
    t_registros registros;  // Contexto de ejecución (registros) [cite: 176]
    t_list* tabla_segmentos; // Para la gestión de memoria por segmentación [cite: 176, 185]
    // ... otros datos de gestión (ej: tiempo de llegada, ráfaga, etc.)
} t_pcb;

typedef struct
{
    int cliente_fd;
    t_log *logger;
} t_args_cliente;

 
#define RESP_OK  ((int8_t)0)
#define RESP_ERR ((int8_t)-1)


typedef struct
{
    uint32_t size;
    void* stream;
} t_buffer;
typedef struct
{
    op_code codigo_operacion;
    t_buffer* buffer;
} t_paquete;

/**
* @brief Imprime un saludo por consola
* @param quien Módulo desde donde se llama a la función
* @return No devuelve nada
*/
void saludar(char* quien);
t_log* iniciar_logger(char*,char*);
t_config* iniciar_config(char*);
int iniciar_servidor(t_log*,char*);
int esperar_cliente(t_log*,int );
int crear_conexion(char *,char*);
void* atender_cliente(void*);
void atender_kernel_scheduler(int, t_log*);
void atender_cpu(int, t_log*);
void atender_memory_stick(int, t_log*);

typedef struct {
    int    fd;
    t_log *logger;
} t_args_ops;

void atender_io(int, t_log*);
void* serializar_paquete(t_paquete*,int);
void crear_buffer(t_paquete*);
t_paquete* crear_paquete(op_code);
t_list* recibir_paquete(int);
int recibir_operacion(int);
void agregar_a_paquete(t_paquete*, void*, int);
void enviar_paquete(t_paquete*, int);
void eliminar_paquete(t_paquete*);void* serializar_paquete(t_paquete*, int);
void enviar_solicitud_io(int socket_io, t_tipo_io tipo_io, uint32_t pid, uint32_t parametro, void* contenido, uint32_t tam_contenido, t_log* logger);
void* recibir_respuesta_io(int socket_io);
void atender_solicitud_io(int, t_log*);
void enviar_respuesta_io(int socket_scheduler, t_tipo_io tipo_io, void* contenido, uint32_t tam_contenido);
void enviar_creacion_proceso_a_memoria(int , uint32_t , char* );

#endif
