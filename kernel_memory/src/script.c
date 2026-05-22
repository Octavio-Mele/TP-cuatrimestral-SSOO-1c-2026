#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scripts.h"

char **cargar_instrucciones(char *path) {
    FILE *archivo = fopen(path, "r");
    if (!archivo) return NULL;
 
    char **instrucciones = malloc(sizeof(char *) * 256);
    char linea[1024];
    int i = 0;
 
    while (fgets(linea, sizeof(linea), archivo)) {
        linea[strcspn(linea, "\n")] = '\0';
        instrucciones[i] = strdup(linea); //copia la línea a memoria dinámica
        i++;
    }
 
    instrucciones[i] = NULL; //marca el final del array
    fclose(archivo);
    return instrucciones;
}
 
//liberra el array de instrucciones y cada string dentro.
void liberar_instrucciones(char **instrucciones) {
    if (!instrucciones) return;
    for (int i = 0; instrucciones[i] != NULL; i++)
        free(instrucciones[i]);
    free(instrucciones);
}
 