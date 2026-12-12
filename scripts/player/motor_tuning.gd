class_name MotorTuning
extends Resource
## Every number that decides how moving feels. F1 in the game shows them as sliders.

@export_group("Running")
@export_range(1.0, 4.0, 0.1) var walk_speed := 1.8       ## m/s with the walk key held
@export_range(3.0, 8.0, 0.1) var jog_speed := 5.0        ## m/s reached almost at once
@export_range(5.0, 12.0, 0.1) var top_speed := 8.5       ## m/s built up by keeping going
@export_range(10.0, 80.0, 1.0) var push_off := 34.0      ## m/s² up to jog_speed
@export_range(0.5, 15.0, 0.1) var build_up := 2.6        ## m/s² from there to top_speed
@export_range(5.0, 60.0, 1.0) var brake := 20.0          ## m/s² with nothing pressed
@export_range(10.0, 90.0, 1.0) var plant := 44.0         ## m/s² when asked to go back the other way
@export_range(0.5, 20.0, 0.1) var ease_off := 3.0        ## m/s² lost while faster than asked for

@export_group("Turning")
@export_range(180.0, 1440.0, 10.0) var turn_slow := 900.0   ## degrees a second, standing
@export_range(60.0, 720.0, 10.0) var turn_fast := 260.0     ## and at top speed
@export_range(0.0, 6.0, 0.1) var turn_cost := 1.6           ## m/s lost for each radian turned at top speed
@export_range(90.0, 175.0, 1.0) var reverse_angle := 120.0  ## degrees from which a turn is a stop and a new start

@export_group("Jumping")
@export_range(0.4, 2.5, 0.05) var jump_height := 1.1     ## metres
@export_range(8.0, 40.0, 0.5) var gravity_up := 18.0     ## m/s² rising
@export_range(8.0, 50.0, 0.5) var gravity_down := 24.0   ## m/s² falling
@export_range(10.0, 80.0, 1.0) var fall_most := 45.0     ## m/s
@export_range(0.0, 30.0, 0.5) var air_steer := 9.0       ## m/s² of say over the direction in the air
@export_range(0.0, 0.4, 0.01) var jump_early := 0.15     ## seconds a press before landing stays good
@export_range(0.0, 0.3, 0.01) var jump_late := 0.1       ## seconds after leaving an edge that a jump still works

@export_group("Landing")
@export_range(2.0, 15.0, 0.5) var land_soft := 8.0       ## m/s downwards that costs nothing
@export_range(6.0, 30.0, 0.5) var land_hard := 17.0      ## m/s downwards that costs the most
@export_range(0.0, 1.0, 0.05) var land_loss := 0.7       ## share of the speed lost then

@export_group("Sliding")
@export_range(2.0, 8.0, 0.1) var slide_from := 4.2       ## m/s it takes to go into a slide
@export_range(0.0, 3.0, 0.1) var slide_kick := 0.8       ## m/s gained going down
@export_range(0.5, 12.0, 0.1) var slide_grip := 3.4      ## m/s² lost on the flat
@export_range(0.0, 2.0, 0.05) var slide_slope := 1.0     ## how much of gravity a slope gives
@export_range(0.5, 4.0, 0.1) var slide_end := 2.4        ## m/s at which it turns into a crouch
@export_range(8.0, 25.0, 0.5) var slide_most := 14.0     ## m/s downhill
@export_range(0.0, 180.0, 5.0) var slide_turn := 70.0    ## degrees a second
@export_range(0.0, 2.0, 0.05) var slide_rest := 0.5      ## seconds before the kick is given again
@export_range(0.5, 4.0, 0.1) var crouch_speed := 2.2     ## m/s

@export_group("Parkour")
@export_range(0.05, 0.5, 0.01) var vault_reach := 0.2    ## seconds ahead that a press still takes the obstacle
@export_range(0.0, 8.0, 0.1) var vault_from := 3.0       ## m/s it takes to vault; slower he gets onto it
@export_range(2.0, 9.0, 0.1) var vault_least := 5.0      ## m/s over it, at least
@export_range(2.0, 15.0, 0.5) var vault_rise := 7.0      ## m/s upwards at most, over or onto low things
@export_range(0.0, 1.0, 0.05) var mount_keep := 0.9      ## share of the speed kept getting onto low things
@export_range(1.0, 10.0, 0.1) var climb_rise := 4.2      ## m/s upwards, climbing
@export_range(0.0, 8.0, 0.1) var climb_leave := 4.0      ## m/s when up
@export_range(0.3, 4.0, 0.1) var shimmy_speed := 1.4     ## m/s along an edge
@export_range(2.0, 8.0, 0.1) var wall_from := 4.5        ## m/s it takes to run on a wall
@export_range(0.3, 4.0, 0.05) var wall_time := 1.4       ## seconds
@export_range(0.0, 8.0, 0.1) var wall_lift := 3.0        ## m/s upwards at the start
@export_range(0.0, 24.0, 0.5) var wall_gravity := 6.5    ## m/s²
@export_range(0.0, 6.0, 0.1) var wall_drag := 0.8        ## m/s² lost on a wall
@export_range(0.2, 2.0, 0.05) var kick_out := 0.8        ## how much off the wall a kick goes, against along it
@export_range(1.0, 8.5, 0.1) var balance_speed := 4.5    ## m/s on narrow things
@export_range(0.0, 10.0, 0.5) var balance_help := 4.0    ## how strongly he is kept on their middle
@export_range(0.05, 1.0, 0.05) var roll_early := 0.35    ## seconds before landing that crouch makes it a roll
@export_range(0.2, 1.2, 0.05) var roll_time := 0.5       ## seconds
@export_range(0.0, 1.0, 0.05) var roll_keep := 0.95      ## share of the speed kept

@export_group("Camera")
@export_range(0.0, 15.0, 0.5) var cam_tilt := 5.0        ## degrees, running on a wall
@export_range(1.5, 7.0, 0.1) var cam_distance := 3.3     ## metres behind, standing
@export_range(0.0, 3.0, 0.1) var cam_pull := 0.7         ## metres further at top speed
@export_range(0.0, 1.0, 0.05) var cam_side := 0.35       ## metres to the right
@export_range(50.0, 100.0, 1.0) var cam_fov := 72.0      ## degrees, standing
@export_range(0.0, 35.0, 1.0) var cam_fov_speed := 14.0  ## degrees more at top speed
@export_range(0.0, 0.3, 0.01) var cam_ahead := 0.09      ## seconds of movement it looks ahead
@export_range(0.0, 0.2, 0.005) var cam_dip := 0.03       ## metres down for each m/s of a landing
@export_range(0.02, 0.5, 0.01) var mouse_speed := 0.12   ## degrees for each count
@export_range(60.0, 400.0, 10.0) var stick_speed := 200.0 ## degrees a second


func jump_speed() -> float:
	return sqrt(2.0 * gravity_up * jump_height)
