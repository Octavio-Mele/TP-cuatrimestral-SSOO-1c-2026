#include <utils/utils.h>

int main() 
{
    int conexion;
	char* ip;
	char* puerto;
	char* valor;
    int fd_escucha;
    int server_fd;
    int cliente_fd;
    int8_t cod_operacion;
    int8_t respuesta_ok = 0;
	t_log* logger;
	t_config* config;
    //saludar("kernel_memory");
   
    logger = iniciar_logger("kernel_memory.log","kmemory");
	log_info(logger,"Estamos en kernel memory");
    config = iniciar_config("kernel_memory.config");
    valor = config_get_string_value(config,"CLAVE");
	ip = config_get_string_value(config,"IP");
	puerto = config_get_string_value(config,"PUERTO");
    server_fd = iniciar_servidor(logger, puerto);
       for (int i = 0; i < 4; i++)
        {
                cliente_fd = esperar_cliente(logger, server_fd);


        if (cliente_fd != -1) {
            log_info(logger, "Ya puedo hablar con el cliente en el socket %d", cliente_fd);
        }
        int bytes = recv(cliente_fd, &cod_operacion, sizeof(int8_t), MSG_WAITALL);
        if (bytes <= 0) {
        log_error(logger, "El cliente se desconectó antes de saludar.");
        } else if (cod_operacion == 1) {
        log_info(logger, "Se conectó un cliente Enviando confirmación...");
        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
       }
       
        }
    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}
