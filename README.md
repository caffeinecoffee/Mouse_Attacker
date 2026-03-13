⚔ Attacker Program (Mouse Behavior Attack Simulator)

- Overview
This project implements an automated attacker simulation targeting mouse behavior–based authentication systems.
The attacker receives synthetic mouse coordinates from the defender module via IPC communication and attempts to reproduce user-like mouse behavior by programmatically generating mouse movements and clicks.
This module is designed to evaluate the resilience of behavioral authentication systems against automated imitation attacks.

⚙ Key Features
🖱 Automated Mouse Movement Simulation
Replays received mouse coordinates to mimic user interaction.
- Attack Behavior Visualization
Displays attacker-generated mouse events inside the UI.
- Named Pipe Communication
Receives generated coordinates from the defender program.
- Click Event Injection
Programmatically triggers mouse clicks based on received behavioral patterns.
- Attack Path Tracking
Visualizes automated mouse movement paths for analysis.


🧪 Research Purpose
This program is part of a security research framework for analyzing vulnerabilities in mouse behavior authentication systems.
The attack simulation enables:
- Testing robustness of behavioral biometrics
- Evaluating replay and imitation attacks
- Developing countermeasures against automated input generation


🖥 Development Environment
- Language: C++
- Framework: MFC (Microsoft Foundation Classes)
- OS: Windows
- IDE: Visual Studio 2022
- Communication: Named Pipe IPC

⚠ Disclaimer
This software is intended for academic research and security experimentation only.

https://github.com/user-attachments/assets/bb4eba8f-209d-4d91-b4a1-445db16aa8c7

