#ifndef UTILS_HELLO_H_
#define UTILS_HELLO_H_

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <commons/log.h>
#include <commons/config.h>
#include <sys/socket.h>  
#include <netdb.h>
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
#endif
