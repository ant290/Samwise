using Microsoft.Extensions.Logging;
using Moq;
using SamwiseBlazor.DatabaseModels;
using SamwiseBlazor.Services;

namespace SamwiseBlazor.Tests;

public class AlertServiceTests
{
    [Fact]
    public void GetAlerts_ReturnsConfiguredSensorWithLatestReading()
    {
        var sensorDataService = new Mock<ISensorDataService>();
        var logger = new Mock<ILogger<AlertService>>();
        sensorDataService.Setup(service => service.GetSensorDevices()).Returns(
        [
            new SensorDevice { Id = 7, Name = "Raised bed" }
        ]);
        sensorDataService.Setup(service => service.GetSensorDetails(7)).Returns(
        [
            new SensorDetails
            {
                SensorDeviceId = 7,
                SensorId = 2,
                SensorType = SensorType.Temperature,
                Description = "Bed sensor",
                AlertFloat = 35
            }
        ]);
        sensorDataService.Setup(service => service.GetLatestReadings(7)).Returns(
        [
            new FlatSensorReading
            {
                SourceDeviceId = 7,
                SensorId = 2,
                SensorType = SensorType.Temperature,
                ValueFloat = 38
            }
        ]);

        var alerts = new AlertService(sensorDataService.Object, logger.Object).GetAlerts();

        var alert = Assert.Single(alerts);
        Assert.Equal(7, alert.SensorDeviceId);
        Assert.Equal("Raised bed", alert.SensorDeviceName);
        Assert.Equal(2, alert.SensorId);
        Assert.Equal("Bed sensor", alert.SensorDescription);
        Assert.Equal(35, alert.AlertFloat);
        Assert.Equal(38, alert.LastReading.ValueFloat);
    }

    [Fact]
    public void GetAlerts_IgnoresSensorsWithoutAlertValueOrLatestReading()
    {
        var sensorDataService = new Mock<ISensorDataService>();
        sensorDataService.Setup(service => service.GetSensorDevices()).Returns(
        [
            new SensorDevice { Id = 7 }
        ]);
        sensorDataService.Setup(service => service.GetSensorDetails(7)).Returns(
        [
            new SensorDetails { SensorDeviceId = 7, SensorId = 1, SensorType = SensorType.Humidity },
            new SensorDetails { SensorDeviceId = 7, SensorId = 2, SensorType = SensorType.Humidity, AlertFloat = 70 },
            new SensorDetails { SensorDeviceId = 7, SensorId = 3, SensorType = SensorType.Humidity, AlertFloat = 70 }
        ]);
        sensorDataService.Setup(service => service.GetLatestReadings(7)).Returns(
        [
            new FlatSensorReading { SourceDeviceId = 7, SensorId = 2, SensorType = SensorType.Humidity, ValueFloat = 80 }
        ]);
    
        var logger = new Mock<ILogger<AlertService>>();
        var alerts = new AlertService(sensorDataService.Object, logger.Object).GetAlerts();

        var alert = Assert.Single(alerts);
        Assert.Equal(2, alert.SensorId);
    }
}