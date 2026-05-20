#include <utils/utils.h>
#include <swap.h>
#include <fcntl.h>
#include <unistd.h>

int        swap_fd    = -1; //-1 es el valor de no inicializado
uint32_t   block_size = 0;
uint32_t   swap_size  = 0;

int swap_write_block(uint32_t num_bloque, uint8_t *data, t_log *logger) {
    off_t offset = (off_t)num_bloque * block_size;
 
    lseek(swap_fd, offset, SEEK_SET);
    write(swap_fd, data, block_size);
 
    log_info(logger, "## Escritura del bloque: %u", num_bloque);
    return 0;
}

uint8_t *swap_read_block(uint32_t num_bloque, t_log *logger) {
    off_t offset = (off_t)num_bloque * block_size;
 
    uint8_t *buf = malloc(block_size);
 
    lseek(swap_fd, offset, SEEK_SET);
    read(swap_fd, buf, block_size);
 
    log_info(logger, "## Lectura del bloque: %u", num_bloque);
    return buf;
}

void atender_km(int km_fd, t_log *logger) {
    int8_t op;
 
    while (recv(km_fd, &op, sizeof(int8_t), MSG_WAITALL) > 0) { //MSG_WAITALL: es para esperar a tener todos los bytes pedidos, aca solo usamos 1.
 
        switch ((t_op_swap)op) {
 
            case OP_SWAP_WRITE_BLOCK: {
                uint32_t num_bloque;
                recv(km_fd, &num_bloque, sizeof(uint32_t), MSG_WAITALL);
 
                uint32_t tamanio;
                recv(km_fd, &tamanio, sizeof(uint32_t), MSG_WAITALL);
 
                uint8_t *data = malloc(tamanio);
                recv(km_fd, data, tamanio, MSG_WAITALL);
 
                swap_write_block(num_bloque, data, logger);
                free(data);
 
                int8_t resp = RESP_OK;
                send(km_fd, &resp, sizeof(int8_t), 0);
                break;
            }
 
            case OP_SWAP_READ_BLOCK: {
                uint32_t num_bloque;
                recv(km_fd, &num_bloque, sizeof(uint32_t), MSG_WAITALL);
 
                uint8_t *data = swap_read_block(num_bloque, logger);
 
                send(km_fd, &block_size, sizeof(uint32_t), 0);
                send(km_fd, data, block_size, 0);
                free(data);
                break;
            }
        }
    }
 
    log_warning(logger, "Kernel Memory se desconecto.");
}

int main(int argc, char *argv[])
{

    t_log    *logger = iniciar_logger("swap.log", "swap");
    t_config *config = iniciar_config(argv[1]);


    char        *ip = config_get_string_value(config, "IP");
    char  *puertokm = config_get_string_value(config, "PUERTOKM");
    char *swap_path = config_get_string_value (config, "SWAP_FILE_PATH");
    swap_size       = (uint32_t)config_get_int_value(config, "SWAP_FILE_SIZE");
    block_size      = (uint32_t)config_get_int_value(config, "BLOCK_SIZE");

    swap_fd = open(swap_path, O_RDWR | O_CREAT, 0644);
    ftruncate (swap_fd, swap_size);




    int km_fd = crear_conexion(ip, puertokm);
 
    int8_t tipo = SWAP;
    send(km_fd, &tipo, sizeof(int8_t), 0);
 
    send(km_fd, &block_size, sizeof(uint32_t), 0);
    send(km_fd, &swap_size,  sizeof(uint32_t), 0);
 
    int8_t respuesta;
    recv(km_fd, &respuesta, sizeof(int8_t), MSG_WAITALL);
 
    if (respuesta == RESP_OK) {
        log_info(logger, "## Conectado a Kernel Memory");
    } else {
        log_error(logger, "Handshake con Kernel Memory fallido.");
        return 1;
    }
 
    atender_km(km_fd, logger);
 
    close(km_fd);
    close(swap_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;

}
