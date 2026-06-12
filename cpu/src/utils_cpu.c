#include "utils_cpu.h"

//------------------- Ciclo de Instrucción de la CPU -------------------//
void ejecutar_proceso(int socket_memoria, int socket_kernel, t_registros* registros, uint32_t pid, t_log* logger) {
    bool esta_activo = true;
    while (esta_activo)
    {
        //--------------- FETCH ---------------//
        char* instruccion = solicitar_instruccion(socket_memoria, pid, registros->PC); //no anda pq falta memoria
        log_info(logger, "## PID: %u - FETCH - Program Counter: %u", pid, registros->PC);
        //--------------- DECODE ---------------//
        //Separar la instrucción en los distintos parámetros
        char** tokens = string_split(instruccion, " ");
        // Pasar el nombre de la instrucción al enum de instrucciones
        t_instrucciones nombre_instruccion = filtrar_instruccion(tokens[0]);
        //--------------- EXECUTE ---------------//
        bool salto_realizado = false;
        switch (nombre_instruccion){
            case SET:
                log_info(logger, "## PID: %u - Ejecutando: SET - %s %s", pid, tokens[1], tokens[2]);
                asignar_valor_registro(registros, tokens[1], (uint32_t)atoi(tokens[2]));
                break;
            
            case SUM: 
                {
                    log_info(logger, "## PID: %u - Ejecutando: SUM - %s %s", pid, tokens[1], tokens[2]);
                    uint32_t var_sum1 = obtener_valor_registro(registros, tokens[1]);
                    uint32_t var_sum2 = obtener_valor_registro(registros, tokens[2]);
                    asignar_valor_registro(registros, tokens[1], var_sum1 + var_sum2);
                }
                break;
                
            case SUB:
                {
                    log_info(logger, "## PID: %u - Ejecutando: SUB - %s %s", pid, tokens[1], tokens[2]);
                    uint32_t var_sub1 = obtener_valor_registro(registros, tokens[1]);
                    uint32_t var_sub2 = obtener_valor_registro(registros, tokens[2]);
                    asignar_valor_registro(registros, tokens[1], var_sub1 - var_sub2);
                }
                break;

            case JNZ:
                log_info(logger, "## PID: %u - Ejecutando: JNZ - %s %s", pid, tokens[1], tokens[2]);
                if (obtener_valor_registro(registros, tokens[1]) != 0) {
                    registros->PC = (uint32_t)atoi(tokens[2]);
                    salto_realizado = true;
                }
                break;

            case SLEEP:
                log_info(logger, "## PID: %u - Ejecutando: SLEEP - %s", pid, tokens[1]);
                registros->PC++; // avanzamos el registro de PC para enviar el contexto actualizado al Kernel
                // Convertimos el tiempo que viene de tokens[1] a número
                uint32_t tiempo_sleep = (uint32_t)atoi(tokens[1]);
                // Envíamos el contexto con motivo SLEEP
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_SLEEP, tiempo_sleep);
                esta_activo = false; //Salimos del ciclo de instrucción
                break;
            case STDIN:
                log_info(logger, "## PID: %u - Ejecutando: STDIN", pid);
                registros->PC++;
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_STDIN, 0);
                esta_activo = false;
                break;

            case STDOUT:
                log_info(logger, "## PID: %u - Ejecutando: STDOUT", pid);
                registros->PC++;
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_STDOUT, 0);
                esta_activo = false;
                break;
            case EXIT:
                log_info(logger, "## PID: %u - Ejecutando: EXIT", pid);
                registros->PC++; //aunque el proceso termina, lo incrementamos por consistencia
                // Enviamos el contexto con motivo EXIT (parámetro extra en 0)
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_EXIT, 0);
                esta_activo = false;
                break;

            default:
                log_error(logger, "Instrucción no reconocida.");
                esta_activo = false;
                break;
                
            //Faltan instrucciones de acceso a memoria - Check3
        }
        //--------------- FIN DEL CICLO ---------------//
        if (!salto_realizado && esta_activo) {
            registros->PC++;
        }
        // Limpieza de memoria de la instrucción actual
        free(instruccion);
        string_array_destroy(tokens);
    }
}

//-------------------Filtro de instrucciones---------------------//
t_instrucciones filtrar_instruccion(char* texto_instruccion){
    if (strcmp(texto_instruccion, "SET") == 0) return SET;
    if (strcmp(texto_instruccion, "SUM") == 0) return SUM;
    if (strcmp(texto_instruccion, "SUB") == 0) return SUB;
    if (strcmp(texto_instruccion, "JNZ") == 0) return JNZ;
    if (strcmp(texto_instruccion, "SLEEP") == 0) return SLEEP;
    if (strcmp(texto_instruccion, "STDIN") == 0) return STDIN;
    if (strcmp(texto_instruccion, "STDOUT") == 0) return STDOUT;
    if (strcmp(texto_instruccion, "EXIT") == 0) return EXIT;
    return UNKNOWN;
}

//----------------Función de recepción de instrucciones---------------------//
char* recibir_instruccion(int socket_memoria){
    // El Kernel Memory debería enviar primero un entero de 32 bits con la longitud y luego el texto.

    // Recibir tamaño de instrucción
    // MSG_WAITALL asegura que recibimos los 4 bytes del uint32_t
    uint32_t tamanio;
    int bytes_recibidos = recv(socket_memoria, &tamanio, sizeof(uint32_t), MSG_WAITALL);
    if (bytes_recibidos <= 0) {
        return NULL;  
    }

    //Reserva de memoria para el texto
    char* buffer = malloc(tamanio + 1);
    if (buffer == NULL) {
        return NULL;
    }

    //Recibir el texto
    recv(socket_memoria, buffer, tamanio, MSG_WAITALL);
    buffer[tamanio] = '\0';
    return buffer;
}

//---------------Función de solicitud de instrucciones---------------------//
char* solicitar_instruccion(int socket_memoria, uint32_t pid, uint32_t PC) {
    //Creación de paquete con código FETCH
    t_paquete* paquete = crear_paquete(FETCH);

    //Agregado de PID y registro PC
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &PC, sizeof(uint32_t));

    //Envío y liberación de memoria
    enviar_paquete(paquete, socket_memoria);
    eliminar_paquete(paquete);

    //Recepción de la respuesta
    char* instruccion = recibir_instruccion(socket_memoria);
    return instruccion;
}

//----------------Funciones referentes a los registros---------------------//
uint32_t obtener_valor_registro(t_registros* registros, char* nombre_registro) {
    
    // Registros de 8 bits (Casteamos a uint32_t para que la función sea uniforme)
    if (strcmp(nombre_registro, "AX") == 0) return (uint32_t)registros->AX;
    if (strcmp(nombre_registro, "BX") == 0) return (uint32_t)registros->BX;
    if (strcmp(nombre_registro, "CX") == 0) return (uint32_t)registros->CX;
    if (strcmp(nombre_registro, "DX") == 0) return (uint32_t)registros->DX;

    // Registros de 32 bits
    if (strcmp(nombre_registro, "EAX") == 0) return registros->EAX;
    if (strcmp(nombre_registro, "EBX") == 0) return registros->EBX;
    if (strcmp(nombre_registro, "ECX") == 0) return registros->ECX;
    if (strcmp(nombre_registro, "EDX") == 0) return registros->EDX;
    if (strcmp(nombre_registro, "SI") == 0) return registros->SI;
    if (strcmp(nombre_registro, "DI") == 0) return registros->DI;
    if (strcmp(nombre_registro, "PC") == 0) return registros->PC;

    return 0;
}

void asignar_valor_registro(t_registros* registros, char* nombre_registro, uint32_t valor) {
    // Registros de 8 bits
    if (strcmp(nombre_registro, "AX") == 0) registros->AX = (uint8_t)valor;
    else if (strcmp(nombre_registro, "BX") == 0) registros->BX = (uint8_t)valor; 
    else if (strcmp(nombre_registro, "CX") == 0) registros->CX = (uint8_t)valor; 
    else if (strcmp(nombre_registro, "DX") == 0) registros->DX = (uint8_t)valor; 

    // Registros de 32 bits
    else if (strcmp(nombre_registro, "EAX") == 0)  registros->EAX = valor;
    else if (strcmp(nombre_registro, "EBX") == 0)  registros->EBX = valor;
    else if (strcmp(nombre_registro, "ECX") == 0)  registros->ECX = valor;
    else if (strcmp(nombre_registro, "EDX") == 0)  registros->EDX = valor;
    else if (strcmp(nombre_registro, "SI") == 0) registros->SI = valor;
    else if (strcmp(nombre_registro, "DI") == 0) registros->DI = valor;
    else if (strcmp(nombre_registro, "PC") == 0) registros->PC = valor;
}

//------------------- Devolución de contexto a KS -------------------//
void devolver_contexto_al_kernel(int socket_kernel, uint32_t pid, t_registros* registros, int8_t motivo, uint32_t parametro_extra) {
    //Creación del paquete con el mótivo de desalojo
    t_paquete* paquete = crear_paquete((op_code)motivo);

    //Agregado de PID, parámetro extra (en SLEEP el tiempo, en EXIT 0) y struct de registros completo
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &parametro_extra, sizeof(uint32_t));
    agregar_a_paquete(paquete, registros, sizeof(t_registros));

    //Envío del paquete y liberación de memoria
    enviar_paquete(paquete, socket_kernel);
    eliminar_paquete(paquete);
}
//ORDEN para KS: Motivo, PID, extra, registros
