#include <utils/utils.h>

// Prototipos de las funciones
t_instrucciones filtrar_instruccion(char* texto_instruccion);
char* recibir_instruccion(int socket_memoria);
char* solicitar_instruccion(int socket_memoria, uint32_t pid, uint32_t pc);
//void ejecutar_proceso(int socket_memoria, t_registros* registros, uint32_t pid, t_log* logger);
uint32_t obtener_valor_registro(t_registros* registros, char* nombre_registro);
void asignar_valor_registro(t_registros* registros, char* nombre_registro, uint32_t valor);

int main(int argc, char *argv[])
{
    char *id_cpu = argv[2];         //extrae el id de CPU (se espera por ej: ./bin/cpu cpu.config 1)
    int32_t id_cpu_int = atoi(id_cpu);      //convierte la id a entero
    char nombre_log[50];            //nombre de archivo log de la nueva cpu
    int conexion;
    char *ip;
    char *puertoKs;
    char *puertoMs;
    char *puertoKm;
    

    int8_t tipo = CPU;
    int8_t respuesta = -1;

    t_log *logger;
    t_config *config;

    // logger
    sprintf(nombre_log,"cpu(%s).log",id_cpu);   //arma el nombre del log sumando la id
    logger = iniciar_logger(nombre_log, "cpu");
    

    // config
    config = iniciar_config("cpu.config");
    ip = config_get_string_value(config, "IP");
    puertoKm = config_get_string_value(config, "PUERTOKM");
    puertoKs = config_get_string_value(config, "PUERTOKS");
    puertoMs = config_get_string_value(config, "PUERTOMS");

    //-----------------------Conexion y handshake con Kernel Memory-----------------------//
    conexion = crear_conexion(ip, puertoKm);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Memory");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //-----------------------Conexion y handshake con Memory Stick-----------------------//
    conexion = crear_conexion(ip, puertoMs);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Memory Stick");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }
    //-----------------------Conexion y handshake con Kernel Scheduler-----------------------//
    conexion = crear_conexion(ip, puertoKs);
    send(conexion, &tipo, sizeof(int8_t), 0);
    send(conexion, &id_cpu_int, sizeof(int32_t), 0);
    recv(conexion, &respuesta, sizeof(int8_t), MSG_WAITALL);
    if (respuesta == 0)
    {
        log_info(logger, "## Conectado a Kernel Scheduler");
    }
    else
    {
        log_error(logger, "Handshake fallido.");
    }

    void ejecutar_proceso(int socket_memoria, t_registros* registros, uint32_t pid) {
        bool esta_activo = true;
        while (esta_activo)
        {
            //--------------- FETCH ---------------//
            char* instruccion = solicitar_instruccion(socket_memoria, pid, registros->PC);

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
                    log_info(logger, "## PID: %u - Ejecutando: SUM - %s %s", pid, tokens[1], tokens[2]);
                    uint32_t v1 = obtener_valor_registro(registros, tokens[1]);
                    uint32_t v2 = obtener_valor_registro(registros, tokens[2]);
                    asignar_valor_registro(registros, tokens[1], v1 + v2);
                    break;
                    
                case JNZ:
                    log_info(logger, "## PID: %u - Ejecutando: JNZ - %s %s", pid, tokens[1], tokens[2]);
                    if (obtener_valor_registro(registros, tokens[1]) != 0) {
                        registros->PC = (uint32_t)atoi(tokens[2]);
                        salto_realizado = true;
                    }
                    break;

                case EXIT:
                    log_info(logger, "## PID: %u - Ejecutando: EXIT", pid);
                    esta_activo = false;     // Apagar el bucle
                    break;

                default:
                    log_error(logger, "Instrucción no reconocida.");
                    esta_activo = false;
                    break;
                    

                //TODO - Falta poner Sleep y otras instrucciones
            }

            //--------------- FIN DEL CICLO ---------------//
            if (!salto_realizado) {
                registros->PC++;
            }

            // Limpieza de memoria de la instrucción actual
            free(instruccion);
            string_array_destroy(tokens);

        }
        
    
    
    
    }

    config_destroy(config);
    log_destroy(logger);
    return 0;
}

//-------------------Filtro de instrucciones---------------------//
t_instrucciones filtrar_instruccion(char* texto_instruccion){
    if (strcmp(texto_instruccion, "SET") == 0) return SET;
    if (strcmp(texto_instruccion, "SUM") == 0) return SUM;
    if (strcmp(texto_instruccion, "SUB") == 0) return SUB;
    if (strcmp(texto_instruccion, "JNZ") == 0) return JNZ;
    if (strcmp(texto_instruccion, "SLEEP") == 0) return SLEEP;
    if (strcmp(texto_instruccion, "EXIT") == 0) return EXIT;
    return UNKNOWN;
}

//----------------Función de recepción de instrucciones---------------------//
char* recibir_instruccion(socket_memoria){
    // El Kernel Memory debería enviar primero un entero de 32 bits con la longitud y luego el texto.
    //Recibir tamaño de instrucción
    // MSG_WAITALL asegura que recibimos los 4 bytes del uint32_t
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
char* solicitar_instruccion(int socket_memoria, uint32_t pid, uint32_t pc) {
    int8_t codigo = FETCH;
    // Solicitud de instrucción
    send (socket_memoria, &codigo, sizeof(int8_t), 0);
    send(socket_memoria, &pid, sizeof(uint32_t), 0);
    send(socket_memoria, &PC, sizeof(uint32_t), 0);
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
    if (strcmp(nombre_registro, "AX") == 0) { registros->AX = (uint8_t)valor; return; }
    if (strcmp(nombre_registro, "BX") == 0) { registros->BX = (uint8_t)valor; return; }
    if (strcmp(nombre_registro, "CX") == 0) { registros->CX = (uint8_t)valor; return; }
    if (strcmp(nombre_registro, "DX") == 0) { registros->DX = (uint8_t)valor; return; }

    // Registros de 32 bits
    if (strcmp(nombre_registro, "EAX") == 0) { registros->EAX = valor; return; }
    if (strcmp(nombre_registro, "EBX") == 0) { registros->EBX = valor; return; }
    if (strcmp(nombre_registro, "ECX") == 0) { registros->ECX = valor; return; }
    if (strcmp(nombre_registro, "EDX") == 0) { registros->EDX = valor; return; }
    if (strcmp(nombre_registro, "SI") == 0) { registros->SI = valor; return; }
    if (strcmp(nombre_registro, "DI") == 0) { registros->DI = valor; return; }
    if (strcmp(nombre_registro, "PC") == 0) { registros->PC = valor; return; }
}
