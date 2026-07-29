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
#include "driver/gpio.h"

	
#define PRODUCER_TASK_SIZE					2048 	
#define PRODUCER_TASK_PRIORITY				5

#define CONSUMER_TASK_SIZE					2048 	
#define CONSUMER_TASK_PRIORITY				4

#define CONTROLLER_TASK_SIZE				3072
#define CONTROLLER_TASK_PRIORITY			8 

#define TEST_CORE							1

#define BUTTON_GPIO							GPIO_NUM_4
				
// Actions bites
#define PRODUSER_FINISHED_BIT				(1UL << 0)
#define CONSUMER_FINISHED_BIT				(1UL << 1)
#define ALL_FINISHED_BITS (PRODUSER_FINISHED_BIT | CONSUMER_FINISHED_BIT)


static const char *TAG = "COUNTING SEMAPHORE";

static SemaphoreHandle_t event_counting_semaphore = NULL;

static TaskHandle_t produser_task_handle = NULL;
static TaskHandle_t consumer_task_handle = NULL;
static TaskHandle_t controller_task_handle = NULL;


static const uint32_t TOTAL_EVENT_COUNT = 8U;
static const uint32_t SEMAPHORE_MAX_COUNT = 10U;
static const uint32_t SEAMPHORE_INITIAL_COUNT = 0;
static const uint32_t PRODUSER_PERIOD_MS = 100U;
static const uint32_t CASTOMER_PROCESSING_TIME_MS =350U;


static void produser_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "PRODUSER TASK";
	
	ESP_LOGI(TAG, "Created and waiting start");
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	
	ESP_LOGI(TAG, "Start");
	
	for(uint32_t event = 1; event <= TOTAL_EVENT_COUNT; event++)
	{
		// Imitation of event
		vTaskDelay(pdMS_TO_TICKS(PRODUSER_PERIOD_MS));
		ESP_LOGI(TAG, "Event%" PRIu32 " occurred", event);
		
		BaseType_t status = xSemaphoreGive(event_counting_semaphore);
		if(status == pdTRUE)
		{
			UBaseType_t pending_events = uxSemaphoreGetCount(event_counting_semaphore);
			ESP_LOGI(TAG, "Event stored, pending count=%u", (unsigned)pending_events);
		}
		else 
		{
			// Counter semaphore reached max value 
			ESP_LOGE(TAG, "Semaphore is full, event %" PRIu32 " was not stoped" , event);
		}
	}
	ESP_LOGI(TAG, "Finished");
	
	xTaskNotify(controller_task_handle, PRODUSER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}
	
static void consumer_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "CONSUMER TASK";

	ESP_LOGI(TAG, "Created and waiting start");
	
	for(uint32_t event = 1; event <= TOTAL_EVENT_COUNT; event++)
	{
		ESP_LOGI(TAG, "Waiting for event %" PRIu32, event);
		
		BaseType_t status = xSemaphoreTake(event_counting_semaphore, portMAX_DELAY);
		if(status != pdTRUE)
		{
			ESP_LOGE(TAG, "Failed to take counting semaphore");
			break;
		}
		
		// Successfully take mean: count = count - 1
		UBaseType_t pending_events = uxSemaphoreGetCount(event_counting_semaphore);
		ESP_LOGI(TAG, "Exent %" PRIu32 " received, remaining count=%u", event, (unsigned)pending_events);
		ESP_LOGI(TAG, "Processing event %" PRIu32 "for %" PRIu32 " ms", event, CASTOMER_PROCESSING_TIME_MS);
		
		vTaskDelay(pdMS_TO_TICKS(CASTOMER_PROCESSING_TIME_MS));
		
		ESP_LOGI(TAG, "Event %" PRIu32 " processed", event);
	}
	
	ESP_LOGI(TAG, "Castomer finiched");
	xTaskNotify(controller_task_handle, CONSUMER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}
	
static void controller_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "CONTROLLER TASK";
	
	event_counting_semaphore = xSemaphoreCreateCounting(SEMAPHORE_MAX_COUNT, SEAMPHORE_INITIAL_COUNT);
	if(event_counting_semaphore == NULL)
	{
		ESP_LOGE(TAG, "Failed create event_counting_semaphore");
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
		return;
	}
	
	BaseType_t status = xTaskCreatePinnedToCore(produser_task, "produser_task", PRODUCER_TASK_SIZE, NULL, PRODUCER_TASK_PRIORITY, &produser_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create produser_task");
		
		vSemaphoreDelete(event_counting_semaphore);
		event_counting_semaphore = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(consumer_task, "consumer_task", CONSUMER_TASK_SIZE, NULL, CONSUMER_TASK_PRIORITY, &consumer_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create consumer_task");
		
		vSemaphoreDelete(event_counting_semaphore);
		event_counting_semaphore = NULL;
		
		vTaskDelete(produser_task_handle);
		produser_task_handle = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	ESP_LOGI(TAG, "Starting producer");
	
	xTaskNotifyGive(produser_task_handle);
	
	uint32_t finished_bits = 0;
	
	while((finished_bits & ALL_FINISHED_BITS) != ALL_FINISHED_BITS)
	{
		uint32_t received_bits =0;
		BaseType_t notify_status = xTaskNotifyWait(0, ALL_FINISHED_BITS, &received_bits, portMAX_DELAY);
		if(notify_status == pdTRUE)
		{
			finished_bits |= received_bits;
			ESP_LOGI(TAG, "Finished bits 0x%08" PRIX32, finished_bits);
		}

	} 
	ESP_LOGI(TAG, "Counting semaphore test finished");
		
	produser_task_handle = NULL;
	consumer_task_handle = NULL;
		
	vSemaphoreDelete(event_counting_semaphore);
	event_counting_semaphore = NULL;
		
	vTaskDelete(NULL);
}

void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");
	
	BaseType_t status = xTaskCreatePinnedToCore(controller_task, "controller_task", CONTROLLER_TASK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &controller_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create controller_task");
	}
	
	ESP_LOGI(TAG, "Tasks controller_task created");	
}






















