#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "portmacro.h"
#include "inttypes.h" 

#include "esp_system.h"
#include "string.h"
#include "sdkconfig.h"
#include "esp_cpu.h"

#include "freertos/semphr.h"

#define USE_LOGGER_MUTEX				1
	
#define LOGER_WORKER_COUNT				2U
#define LOGGER_BLOCK_COUNT				5U

#define LOGGER_TASK_STACK_SIZE			2048
#define LOGGER_TASK_PRIORITY			5

#define LOGGER_CONTROLLER_TASK_SIZE		2048
#define LOGGER_CONTROLLER_PRIORITY		5

#define LOGGER_WORKER_CORE				1
#define LOGGER_CONTROLLED_CORE			0


//static const char *TAG = "SHA";

static SemaphoreHandle_t logger_mutex = NULL;

static TaskHandle_t logger_controller_task_handle = NULL;
static TaskHandle_t logger_worker_a_task_handle = NULL;
static TaskHandle_t logger_worker_b_task_handle = NULL;

static bool logger_print_block(const char *task_name, uint32_t block_number)
{
#if USE_LOGGER_MUTEX
	BaseType_t mutex_status = xSemaphoreTake(logger_mutex, pdMS_TO_TICKS(1000));
	if(mutex_status != pdTRUE)
	{
		ESP_LOGW("SHARED_LOGGER", "%s failet to take loger mutex", task_name);
		return false;
	}
#endif	

	// START CRITICAL SECTION !!!
	printf("\n[%s] BRGIN BLOCK %" PRIu32 "\n", 
		task_name, block_number);
	taskYIELD();
	
	printf("[%s] Temperature %" PRIu32 " C\n", 
		task_name, 20U + block_number);
	taskYIELD();
	
	printf("[%s] Vlotage %" PRIu32 " mV\n", 
		task_name, 3300U - block_number * 10U);
	taskYIELD();
	
	printf("[%s] Counter %" PRIu32 " \n", 
		task_name, block_number);
	taskYIELD();
	
	printf("[%s] END block %" PRIu32 " C\n", 
		task_name, block_number);
	taskYIELD();
	
#if USE_LOGGER_MUTEX
	BaseType_t give_status = xSemaphoreGive(logger_mutex);
	if(give_status != pdTRUE)
	{
		ESP_LOGE("SHARED_LOGGER","%s failed to give logger mutex", task_name);
		return false;
	}
#endif
	return true;
}

static void logger_working_task(void *paremeters)
{
	const char *task_name = pcTaskGetName(NULL);
	
	ESP_LOGI("LOGGER_WORKER","%s create and waiting to start", task_name);
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	ESP_LOGI("LOGGER_WORKER", "%s started", task_name);
	
	for(uint32_t block = 0; block < LOGGER_BLOCK_COUNT; block++)
	{
		bool status = logger_print_block(task_name, block);
		if(!status)
		{
			ESP_LOGW("LOGGER_WORKER", "%s failed to print block %" PRIu32,
			task_name, block);
		}
		// Make compete task 
		vTaskDelay(pdMS_TO_TICKS(20));
	}
	ESP_LOGI("LOGGER_WORKER", "%s finished",
		task_name);
	
	xTaskNotifyGive(logger_controller_task_handle);
	vTaskDelete(NULL);
}


static void logger_controller_task(void *paremeters)
{
	const char *TAG = "LOGGER CONTROLLER";
	BaseType_t status;
	
#if USE_LOGGER_MUTEX
	logger_mutex = xSemaphoreCreateMutex();
	if(logger_mutex == NULL)
	{
		ESP_LOGE(TAG, "Failed ceeate mitex");
		logger_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	ESP_LOGI(TAG, "Logger Mutex created");
#endif
	
	status = xTaskCreatePinnedToCore(logger_working_task, "log_working_a", LOGGER_TASK_STACK_SIZE, NULL, LOGGER_TASK_PRIORITY, &logger_worker_a_task_handle, LOGGER_WORKER_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed ceeate logger_working_task_a");
#if USE_LOGGER_MUTEX
		vSemaphoreDelete(logger_mutex);
		logger_mutex = NULL;
#endif
		logger_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(logger_working_task, "log_working_b", LOGGER_TASK_STACK_SIZE, NULL, LOGGER_TASK_PRIORITY, &logger_worker_b_task_handle, LOGGER_WORKER_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed ceeate logger_working_task_b");
		vTaskDelete(logger_worker_a_task_handle);
		logger_worker_a_task_handle = NULL;
#if USE_LOGGER_MUTEX
		vSemaphoreDelete(logger_mutex);
		logger_mutex = NULL;
#endif
		logger_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	// Both task created and ready to task notification
	xTaskNotifyGive(logger_worker_a_task_handle);
	xTaskNotifyGive(logger_worker_b_task_handle);
	
	// Waiting finish working from logger_working_task_a and logger_working_task_b
	uint32_t complected_workers = 0;
	while(complected_workers < LOGER_WORKER_COUNT)
	{
		complected_workers += ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  
	}
	ESP_LOGI(TAG, "Logger test finished, mutex=%s", 
		USE_LOGGER_MUTEX ? "ON" : "OFF");
		
	logger_worker_a_task_handle = NULL;
	logger_worker_b_task_handle = NULL;
	
#if USE_LOGGER_MUTEX
	vSemaphoreDelete(logger_mutex);
	logger_mutex = NULL;
#endif	
	logger_controller_task_handle = NULL;
	vTaskDelete(NULL);
}


void app_main(void)
{
	ESP_LOGI("SHARED_LOGGER", "Aplication started");

	
	BaseType_t status = xTaskCreatePinnedToCore(logger_controller_task, "logger_controller_task",LOGGER_CONTROLLER_TASK_SIZE, NULL, LOGGER_CONTROLLER_PRIORITY, &logger_controller_task_handle, LOGGER_CONTROLLED_CORE);
	if(status != pdPASS)
	{
		ESP_LOGI("SHARED_LOGGER", "Failed to create logger_controller_task_handle");
		
	
	}



	ESP_LOGI("SHARED_LOGGER", "Tasks and queue create susesfuly");	
}



























