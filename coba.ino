#include <Servo.h>
#define trig 3
#define echo 4

void setup()
{
  pinMode(trig, OUTPUT);
  pinMode(echo, INPUT);
  servo.attech;
}
long bacaUltra()
  {
    digitalWrite(trig, LOW);
    delayMicroseconds(2);
    digitalWrite(trig, HIGH);
    delayMicroseconds(10);
    digitalWrite(trig, LOW);

    long durasi = pulseIn(echo, HIGH, 30000);
    return durasi / 29/ 2;
  }

Servo = myservo;

void loop()
{
  long jarak = bacaUltra();
  
  if(jarak < 10){
    my_servo(90);
  }else
    my_servo(90);
  }
}

