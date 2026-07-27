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

	
#define PRODUCER_TASK_SIZE					2048 	
#define PRODUCER_TASK_PRIORITY				5

#define CASTOMER_TASK_SIZE					2048 	
#define CASTOMER_TASK_PRIORITY				5

#define CONTROLLER_TASK_SIZE				3072
#define CONTROLLER_TASK_PRIORITY			8 

#define TEST_CORE							1
				
// Actions bites
#define PRODUSER_FINISHED_BIT				(1UL << 0)
#define CASTOMER_FINISHED_BIT				(1UL << 1)
#define ALL_FINISHED_BITS (PRODUSER_FINISHED_BIT | CASTOMER_FINISHED_BIT)

static const char *TAG = "BYNARY SEMAPHORE";

static const uint32_t EVENT_CONT = 5U;
static const uint32_t EVENT_PERIOD_MS = 100U;
static const uint32_t PROCESSING_TIME_MS = 500U;

static SemaphoreHandle_t event_semaphore = NULL;

static TaskHandle_t producer_task_handle = NULL;
static TaskHandle_t castomer_task_handle = NULL;
static TaskHandle_t contriller_task_handle = NULL;


static void producer_task(void *parameters)
{
	static const char *TAG = "PRODUCER TASK";
	ESP_LOGI(TAG, "task created and waiting start notify");
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	
	ESP_LOGI(TAG, "Start");
	
	for(uint32_t event = 1; event <= EVENT_CONT; event++)
	{
		// Emitation write some data from sensor/device...
		vTaskDelay(EVENT_PERIOD_MS);
		
		ESP_LOGI(TAG, "Event %" PRIu32 " occured", event);
		
		BaseType_t status = xSemaphoreGive(event_semaphore);
		if(status == pdTRUE)
		{
			ESP_LOGI(TAG, "Semaphore given for event  %" PRIu32, event);
		}
		else
		{
			// The event_semaphore can save only 0 or 1, sf you try  xSemaphoreGive after xSemaphoreGive it create error
			ESP_LOGI(TAG, "Semaphore already available, event %" PRIu32 "was not queue", event);
		}
	}
	ESP_LOGI(TAG, "Produser finished");
	xTaskNotify(contriller_task_handle, PRODUSER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}

static void castomer_task(void *parameters)
{
	static const char *TAG = "CASTOMER TASK";
	ESP_LOGI(TAG, "task created and waiting semaphore");
	
	ESP_LOGI(TAG, "Created and waiting for semaphore");
	
	for(uint32_t event = 1; event <= EVENT_CONT; event++)
	{
		ESP_LOGI(TAG, "Waiting for event %" PRIu32, event);
		
		// If semaphore == 0 the task will be in BLOCKED mode
		BaseType_t status = xSemaphoreTake(event_semaphore, portMAX_DELAY);
		if(status != pdTRUE)
		{
			ESP_LOGE(TAG, "Failed to take semaphore");
			continue;
		}
		ESP_LOGI(TAG, "Eevent %" PRIu32, event);
		ESP_LOGI(TAG, "Processing event %" PRIu32, event);
		
		vTaskDelay(PROCESSING_TIME_MS);
		
		ESP_LOGI(TAG, "Processed event %" PRIu32, event);	
	}
	ESP_LOGI(TAG, "Finished");
	xTaskNotify(contriller_task_handle, CASTOMER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}

static void contriller_task(void * parameters)
{
	static const char *TAG = "CONTROLER TASK";
	 
	event_semaphore = xSemaphoreCreateBinary();
	if(event_semaphore == NULL)
	{
		ESP_LOGE(TAG, "BINARY SEMAPHORE created error");
		contriller_task_handle = NULL;
		vTaskDelay(NULL);
	}
	ESP_LOGI(TAG, "BINARY SEMAPHORE created init state of Semaphore is 0");
 
	BaseType_t status = xTaskCreatePinnedToCore(producer_task, "producer_task", PRODUCER_TASK_SIZE, NULL, PRODUCER_TASK_PRIORITY, &producer_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create producer_task");
		
		vSemaphoreDelete(event_semaphore);
		event_semaphore = NULL;
		
		contriller_task_handle = NULL;
		vTaskDelay(NULL);
	}
	
	status = xTaskCreatePinnedToCore(castomer_task, "castomer_task", CASTOMER_TASK_SIZE, NULL, CASTOMER_TASK_PRIORITY, &castomer_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create castomer_task");
		
		vSemaphoreDelete(event_semaphore);
		event_semaphore = NULL;
		
		vTaskDelete(producer_task_handle);
		producer_task_handle = NULL;
		
		contriller_task_handle = NULL;
		vTaskDelay(NULL);
	}
	
	ESP_LOGI(TAG, "Starting producer_task_handle task");
	xTaskNotifyGive(producer_task_handle);
	
	uint32_t finished_bits = 0;
	while((finished_bits & ALL_FINISHED_BITS) != ALL_FINISHED_BITS)
	{
		uint32_t received_bits = 0;
		
		BaseType_t notifi_status = xTaskNotifyWait(0, ALL_FINISHED_BITS, &received_bits, portMAX_DELAY);
		if(notifi_status == pdTRUE)
		{
			finished_bits |= received_bits;
			ESP_LOGI(TAG, "Finished bits: 0x%08" PRIu32, finished_bits);
		}
		
	}
	
	ESP_LOGI(TAG, "Binary semaphore test finished");
	
	vSemaphoreDelete(event_semaphore);
	event_semaphore = NULL;
		
	//vTaskDelete(producer_task_handle);
	producer_task_handle = NULL;
	//vTaskDelete(castomer_task_handle);
	castomer_task_handle = NULL;
		
	contriller_task_handle = NULL;
	vTaskDelete(NULL);
}

void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");

	BaseType_t status = xTaskCreatePinnedToCore(contriller_task, "contriller_task", CONTROLLER_TASK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &contriller_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create contriller_task");
	}
	
	ESP_LOGI(TAG, "Tasks  contriller_task created");	
}






















