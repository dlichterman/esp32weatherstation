using Amazon.DynamoDBv2;
using Amazon.DynamoDBv2.Model;
using Amazon.Lambda.APIGatewayEvents;
using Amazon.Lambda.Core;
using System.Text.Json;


// Assembly attribute to enable the Lambda function's JSON input to be converted into a .NET class.
[assembly: LambdaSerializer(typeof(Amazon.Lambda.Serialization.SystemTextJson.DefaultLambdaJsonSerializer))]

namespace WeatherProject;

public class AuthData
{
    public string ApiKey { get; set; }
}
public class WeatherData
{
    public double? TemperatureBME { get; set; }
    public double? TemperatureDS { get; set; }
    public double? TemperatureSHT { get; set; }
    public double? Pressure { get; set; }
    public double? Humidity { get; set; }
    public double? HumiditySHT { get; set; }
    public double? BatteryVoltage { get; set; }
    public int isLive { get; set; }
}
public class InputObject
{
    public WeatherData data { get; set; }
    public AuthData auth { get; set; }
}

public class Function
{
    private static readonly HttpClient _httpClient = new HttpClient();
    /// <summary>
    /// A C# Lambda function handler for an HTTP request triggered by a Function URL.
    /// </summary>
    public async Task<APIGatewayHttpApiV2ProxyResponse> FunctionHandler(APIGatewayHttpApiV2ProxyRequest request, ILambdaContext context)
    {
        // 1. Log the incoming request to verify the trigger source and payload
        context.Logger.LogInformation($"Received HTTP request via Function URL.");
        context.Logger.LogInformation($"Request Body: {request.Body}");

        // 2. Deserialize the JSON body from the HTTP request into your custom object
        InputObject input;
        try
        {
            input = JsonSerializer.Deserialize<InputObject>(request.Body);
        }
        catch (JsonException jex)
        {
            context.Logger.LogInformation($"{jex.Message}");
            return new APIGatewayHttpApiV2ProxyResponse
            {
                StatusCode = 400, // Bad Request
                Body = "Invalid request body format."
            };
        }

        if (input is null)
        {
            context.Logger.LogInformation("Input null");
            return new APIGatewayHttpApiV2ProxyResponse
            {
                StatusCode = 400,
                Body = "Request body cannot be empty."
            };
        }

        // 3. Implement your business logic
        if(input.auth is null || !validateApiKey(input.auth.ApiKey))
        {
            context.Logger.LogInformation("401 unauthorized");
            return new APIGatewayHttpApiV2ProxyResponse
            {
                StatusCode = 401, // Unauthorized
                Body = "Invalid API key."
            };
        }
        else
        {
            //insert into DynamoDB
            try
            {
                context.Logger.LogInformation("Posting data to DDB");
                AmazonDynamoDBClient client = new AmazonDynamoDBClient();
                string tableName = Environment.GetEnvironmentVariable("ddbtable");

                var request2 = new PutItemRequest
                {
                    TableName = tableName,
                    Item = new Dictionary<string, AttributeValue>()
                      {
                          { "timestamp", new AttributeValue { S = DateTime.UtcNow.ToString() }},
                          {
                            "data",
                            new AttributeValue
                            { S = request.Body }
                          }
                      }
                };
                await client.PutItemAsync(request2);

            }
            catch (Exception ex)
            {
                context.Logger.LogInformation($"{ex.Message}");
            }

            //call wunderground API to post data
            if (input.data.isLive == 2 && !wundergroundEnabled())
            {
                context.Logger.LogInformation("Weather Underground upload is turned off by wuEnabled");
            }
            else if (input.data.isLive == 2)
            {
                // Placeholder for actual API call to Weather Underground
                context.Logger.LogInformation("Posting data to Weather Underground...");

                bool doUpload = true;

                string URL = "http://rtupdate.wunderground.com/weatherstation/updateweatherstation.php?";
                URL += "ID=" + Environment.GetEnvironmentVariable("wuid");
                URL += "&PASSWORD=" + Environment.GetEnvironmentVariable("wupassword");
                URL += "&dateutc=now";
                string tempSensor = Environment.GetEnvironmentVariable("tempSensor");
                double? temp = null;
                double? humidity = input.data.Humidity ?? input.data.HumiditySHT;

                switch (tempSensor)
                {
                    case "BME" :
                        temp = input.data.TemperatureBME;
                        doUpload = temp.HasValue;
                        break;
                    case "DS":
                        if (input.data.TemperatureDS.HasValue)
                        {
                            // Only trust the DS18B20 when it agrees with another sensor
                            double? reference = input.data.TemperatureBME ?? input.data.TemperatureSHT;
                            if (reference.HasValue && Math.Abs(input.data.TemperatureDS.Value - reference.Value) < int.Parse(Environment.GetEnvironmentVariable("tempdiff")))
                            {
                                temp = input.data.TemperatureDS;
                            }
                            else
                            {
                                context.Logger.LogInformation("DS temp sensor drift too high, or no other sensor to check it against");
                            }
                        }
                        else
                        {
                            temp = input.data.TemperatureBME;
                        }
                        doUpload = temp.HasValue;
                        break;
                    case "SHT":
                        temp = input.data.TemperatureSHT ?? input.data.TemperatureBME;
                        humidity = input.data.HumiditySHT ?? input.data.Humidity;
                        doUpload = temp.HasValue;
                        break;
                }

                if (!doUpload)
                {
                    context.Logger.LogInformation("No usable temperature, skipping Weather Underground");
                }
                if (temp.HasValue)
                {
                    URL += "&tempf=" + CtoF(temp.Value).ToString();
                }
                if (temp.HasValue && humidity.HasValue)
                {
                    URL += "&dewptf=" + DewPtF(temp.Value, humidity.Value).ToString();
                }
                if (humidity.HasValue)
                {
                    URL += "&humidity=" + humidity.Value.ToString();
                }
                if (input.data.Pressure.HasValue)
                {
                    URL += "&baromin=" + input.data.Pressure.Value.ToString();
                }
                URL += "&softwaretype=DIYESP32&action=updateraw&realtime=1&rtfreq=60";
                if(doUpload)
                {
                    var resp = await _httpClient.GetAsync(URL);
                    string responseContent = await resp.Content.ReadAsStringAsync();
                    context.Logger.LogInformation(resp.StatusCode.ToString() + " " + responseContent);
                }               

            }
        }

        // 4. Create and return an HTTP response
        var responseBody = new
            {
                status = "success",
                message = $"Processed tempBME:'{input.data.TemperatureBME}' tempDS:'{input.data.TemperatureDS}' pres:'{input.data.Pressure}' hum:'{input.data.Humidity}' tempSHT:'{input.data.TemperatureSHT}' humSHT:'{input.data.HumiditySHT}' battery:'{input.data.BatteryVoltage}'"
            };

        return new APIGatewayHttpApiV2ProxyResponse
        {
            StatusCode = 200, // OK
            Body = JsonSerializer.Serialize(responseBody),
            Headers = new Dictionary<string, string> { { "Content-Type", "application/json" } }
        };
    }

    // Lets the station run its production code without publishing. On unless wuEnabled is set to false, 0, off or no.
    public bool wundergroundEnabled()
    {
        string setting = (Environment.GetEnvironmentVariable("wuEnabled") ?? "").Trim().ToLowerInvariant();
        return setting is not ("false" or "0" or "off" or "no");
    }

    public bool validateApiKey(string apiKey)
    {
        // Placeholder for actual API key validation logic
        return apiKey == Environment.GetEnvironmentVariable("apikey"); ;
    }

    public double DewPtF(double tempC, double humi)
    {
        double ans = (tempC - (14.55 + 0.114 * tempC) * (1 - (0.01 * humi)) - Math.Pow(((2.5 + 0.007 * tempC) * (1 - (0.01 * humi))), 3) - (15.9 + 0.117 * tempC) * Math.Pow((1 - (0.01 * humi)), 14));
        return CtoF(ans);
    }
    public double CtoF(double tempC)
    {
        return (tempC * 9 / 5) + 32;
    }
}
