#ifndef UTILS_HELLO_H_
#define UTILS_HELLO_H_

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <commons/log.h>
#include <commons/config.h>
#include <sys/socket.h>  
#include <netdb.h>
#include <pthread.h>

typedef enum
{
    CPU = 1,
    KERNEL_SCHEDULER = 2,
    MEMORY_STICK = 3,
    SWAP = 4,
    IO = 5
} t_modulo;

typedef struct
{
    int cliente_fd;
    t_log *logger;
} t_args_cliente;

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

#endif
