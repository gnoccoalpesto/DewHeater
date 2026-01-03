using System;


namespace DewController.Driver;

public class Driver
{
    public void Initialize()
    {
    }

    public static DewControllerDevice CreateDevice(string baseAddress, System.Net.Http.HttpMethod method)
    {
        return new DewControllerDevice(baseAddress, method);
    }
}